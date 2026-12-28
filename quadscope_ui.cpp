cpp
#include <SDK/foobar2000.h>
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <cmath>
#include <algorithm>

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")

namespace {

static const GUID g_quadscope_guid = {
    0x9b4d2a11, 0x7c3e, 0x4f8a, { 0x81, 0x22, 0x55, 0x66, 0x77, 0x88, 0x99, 0xaa }
};

class QuadScopeWindow : public ui_element_instance {
public:
    QuadScopeWindow(HWND parent, ui_element_config::ptr cfg, ui_element_instance_callback_ptr cb)
        : m_config(cfg), m_callback(cb) {
        static bool registered = false;
        if (!registered) {
            WNDCLASSW wc = {};
            wc.lpfnWndProc = WndProc;
            wc.hInstance = core_api::get_my_instance();
            wc.lpszClassName = L"QuadScopeD2DClass";
            wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
            RegisterClassW(&wc);
            registered = true;
        }

        D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &m_d2dFactory);
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                            reinterpret_cast<IUnknown**>(&m_dwriteFactory));

        if (m_dwriteFactory) {
            m_dwriteFactory->CreateTextFormat(
                L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                14.0f, L"en-us", &m_textFormat);
            if (m_textFormat) {
                m_textFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                m_textFormat->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            }
        }

        try {
            static_api_ptr_t<visualisation_manager> vm;
            vm->create_stream(m_visStream, visualisation_manager::KStreamFlagNewFFT);
            if (m_visStream.is_valid()) {
                m_visStream->request_backlog(0.05);
            }
        } catch (...) {}

        m_hwnd = CreateWindowExW(
            0, L"QuadScopeD2DClass", L"",
            WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN,
            0, 0, 100, 100, parent, nullptr, core_api::get_my_instance(), this);

        SetTimer(m_hwnd, 1, 16, nullptr); // ~60 FPS
    }

    ~QuadScopeWindow() {
        if (m_hwnd) {
            KillTimer(m_hwnd, 1);
            DestroyWindow(m_hwnd);
        }
        DiscardResources();
        if (m_textFormat) m_textFormat->Release();
        if (m_dwriteFactory) m_dwriteFactory->Release();
        if (m_d2dFactory) m_d2dFactory->Release();
    }

    HWND get_wnd() override { return m_hwnd; }
    void set_configuration(ui_element_config::ptr data) override { m_config = data; }
    ui_element_config::ptr get_configuration() override { return m_config; }
    GUID get_guid() override { return g_quadscope_guid; }
    GUID get_subclass() override { return ui_element_subclass_playback_visualisation; }
    void notify(const GUID&, t_size, const void*, t_size) override {}

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        QuadScopeWindow* self = reinterpret_cast<QuadScopeWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            auto cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = reinterpret_cast<QuadScopeWindow*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (self) {
            switch (msg) {
            case WM_SIZE:
                if (self->m_rt) {
                    self->m_rt->Resize(D2D1::SizeU(LOWORD(lp), HIWORD(lp)));
                }
                return 0;
            case WM_TIMER:
                self->UpdateLevels();
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            case WM_PAINT: {
                PAINTSTRUCT ps;
                BeginPaint(hwnd, &ps);
                self->Render();
                EndPaint(hwnd, &ps);
                return 0;
            }
            }
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    void UpdateLevels() {
        float target[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        double time = 0.0;
        if (m_visStream.is_valid() && m_visStream->get_absolute_time(time)) {
            audio_chunk_impl chunk;
            if (m_visStream->get_chunk_absolute(chunk, time - 0.025, 0.025)) {
                const unsigned chCount = chunk.get_channels();
                const unsigned frames = chunk.get_sample_count();
                const audio_sample* data = chunk.get_data();
                if (frames > 0 && chCount > 0) {
                    double sumSq[4] = { 0, 0, 0, 0 };
                    for (unsigned i = 0; i < frames; ++i) {
                        for (unsigned c = 0; c < chCount && c < 4; ++c) {
                            double s = data[i * chCount + c];
                            sumSq[c] += s * s;
                        }
                    }
                    // Map channels: 0=FL, 1=FR, 2=BL (or LFE/SL), 3=BR
                    unsigned idxMap[4] = { 0, 1, 2, 3 };
                    if (chCount >= 6) {
                        // 5.1 layout: FL(0), FR(1), C(2), LFE(3), BL(4), BR(5)
                        idxMap[2] = 4;
                        idxMap[3] = 5;
                    }
                    for (int q = 0; q < 4; ++q) {
                        if (idxMap[q] < chCount) {
                            float rms = static_cast<float>(std::sqrt(sumSq[idxMap[q]] / frames));
                            // Scale RMS onto 0..5 dial (calibrated so ~0.45 RMS hits 5)
                            target[q] = std::min(5.0f, rms * 11.0f);
                        }
                    }
                }
            }
        }
        for (int i = 0; i < 4; ++i) {
            if (target[i] > m_levels[i]) {
                m_levels[i] = m_levels[i] * 0.45f + target[i] * 0.55f; // fast attack
            } else {
                m_levels[i] = m_levels[i] * 0.85f + target[i] * 0.15f; // smooth decay
            }
        }
    }

    void CreateResources() {
        if (m_rt || !m_d2dFactory) return;
        RECT rc;
        GetClientRect(m_hwnd, &rc);
        D2D1_SIZE_U size = D2D1::SizeU(rc.right - rc.left, rc.bottom - rc.top);
        if (size.width == 0 || size.height == 0) return;

        m_d2dFactory->CreateHwndRenderTarget(
            D2D1::RenderTargetProperties(),
            D2D1::HwndRenderTargetProperties(m_hwnd, size),
            &m_rt);

        if (m_rt) {
            m_rt->CreateSolidColorBrush(D2D1::ColorF(0.45f, 0.50f, 0.48f, 0.85f), &m_gridBrush);
            m_rt->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.52f, 0.12f, 0.95f), &m_orangeBrush);
            m_rt->CreateSolidColorBrush(D2D1::ColorF(0.55f, 0.65f, 0.60f, 1.00f), &m_labelBrush);

            D2D1_STROKE_STYLE_PROPERTIES dashProps = D2D1::StrokeStyleProperties(
                D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                D2D1_LINE_JOIN_MITER, 10.0f, D2D1_DASH_STYLE_DOT, 0.0f);
            m_d2dFactory->CreateStrokeStyle(dashProps, nullptr, 0, &m_dotStyle);
        }
    }

    void DiscardResources() {
        if (m_dotStyle) { m_dotStyle->Release(); m_dotStyle = nullptr; }
        if (m_labelBrush) { m_labelBrush->Release(); m_labelBrush = nullptr; }
        if (m_orangeBrush) { m_orangeBrush->Release(); m_orangeBrush = nullptr; }
        if (m_gridBrush) { m_gridBrush->Release(); m_gridBrush = nullptr; }
        if (m_rt) { m_rt->Release(); m_rt = nullptr; }
    }

    void DrawQuadrantWedge(float cx, float cy, float maxR, float level, float startDeg, float endDeg) {
        if (level <= 0.02f || !m_d2dFactory || !m_rt) return;
        float r = (level / 5.0f) * maxR;
        float rOuter = std::min(maxR, r + (maxR * 0.08f)); // soft outer feather

        D2D1_GRADIENT_STOP stops[3];
        stops[0] = { 0.0f, D2D1::ColorF(0.00f, 0.92f, 0.95f, 0.45f) };
        stops[1] = { (r / rOuter), D2D1::ColorF(0.00f, 0.98f, 1.00f, 0.88f) };
        stops[2] = { 1.0f, D2D1::ColorF(0.00f, 0.85f, 0.90f, 0.00f) };

        ID2D1GradientStopCollection* stopCol = nullptr;
        m_rt->CreateGradientStopCollection(stops, 3, &stopCol);
        if (!stopCol) return;

        ID2D1RadialGradientBrush* radBrush = nullptr;
        m_rt->CreateRadialGradientBrush(
            D2D1::RadialGradientBrushProperties(D2D1::Point2F(cx, cy), D2D1::Point2F(0, 0), rOuter, rOuter),
            stopCol, &radBrush);

        if (radBrush) {
            ID2D1PathGeometry* path = nullptr;
            m_d2dFactory->CreatePathGeometry(&path);
            if (path) {
                ID2D1GeometrySink* sink = nullptr;
                if (SUCCEEDED(path->Open(&sink))) {
                    const float deg2rad = 3.14159265f / 180.0f;
                    float a1 = startDeg * deg2rad;
                    float a2 = endDeg * deg2rad;
                    D2D1_POINT_2F p1 = D2D1::Point2F(cx + rOuter * std::cos(a1), cy + rOuter * std::sin(a1));
                    D2D1_POINT_2F p2 = D2D1::Point2F(cx + rOuter * std::cos(a2), cy + rOuter * std::sin(a2));

                    sink->BeginFigure(D2D1::Point2F(cx, cy), D2D1_FIGURE_BEGIN_FILLED);
                    sink->AddLine(p1);
                    sink->AddArc(D2D1::ArcSegment(
                        p2, D2D1::SizeF(rOuter, rOuter), 0.0f,
                        D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
                    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    sink->Close();
                    sink->Release();

                    m_rt->FillGeometry(path, radBrush);
                }
                path->Release();
            }
            radBrush->Release();
        }
        stopCol->Release();
    }

    void Render() {
        CreateResources();
        if (!m_rt) return;

        m_rt->BeginDraw();
        m_rt->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f)); // Pure black background

Use code with caution.
D2D1_SIZE_F sz = m_rt->GetSize();
float cx = sz.width * 0.5f;
float cy = sz.height * 0.5f;
float maxR = std::min(sz.width, sz.height) * 0.43f;
float innerGap = maxR * 0.07f;
if (maxR > 20.0f) {
// 1. Draw glowing cyan wedges for each quadrant (FL, FR, BR, BL)
// Screen Y points downward: Top-Left=180..270, Top-Right=270..360, Bottom-Right=0..90, Bottom-Left=90..180
DrawQuadrantWedge(cx, cy, maxR, m_levels[0], 180.0f, 270.0f); // FL
DrawQuadrantWedge(cx, cy, maxR, m_levels[1], 270.0f, 360.0f); // FR
DrawQuadrantWedge(cx, cy, maxR, m_levels[2], 90.0f, 180.0f);  // BL
DrawQuadrantWedge(cx, cy, maxR, m_levels[3], 0.0f, 90.0f);    // BR
// 2. Draw 5 concentric rings (scales 1 to 5)
for (int i = 1; i <= 5; ++i) {
float r = (maxR / 5.0f) * i;
m_rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r), m_gridBrush, 1.0f);
}
// 3. Draw horizontal & vertical axis lines with center gap
m_rt->DrawLine(D2D1::Point2F(cx - maxR, cy), D2D1::Point2F(cx - innerGap, cy), m_gridBrush, 1.0f);
m_rt->DrawLine(D2D1::Point2F(cx + innerGap, cy), D2D1::Point2F(cx + maxR, cy), m_gridBrush, 1.0f);
m_rt->DrawLine(D2D1::Point2F(cx, cy - maxR), D2D1::Point2F(cx, cy - innerGap), m_gridBrush, 1.0f);
m_rt->DrawLine(D2D1::Point2F(cx, cy + innerGap), D2D1::Point2F(cx, cy + maxR), m_gridBrush, 1.0f);
// 4. Draw orange dotted 45-degree diagonal lines
float diagR = maxR * 0.94f;
float d = 0.70710678f;
m_rt->DrawLine(D2D1::Point2F(cx - innerGap * d, cy - innerGap * d),
D2D1::Point2F(cx - diagR * d, cy - diagR * d), m_orangeBrush, 1.8f, m_dotStyle);
m_rt->DrawLine(D2D1::Point2F(cx + innerGap * d, cy - innerGap * d),
D2D1::Point2F(cx + diagR * d, cy - diagR * d), m_orangeBrush, 1.8f, m_dotStyle);
m_rt->DrawLine(D2D1::Point2F(cx - innerGap * d, cy + innerGap * d),
D2D1::Point2F(cx - diagR * d, cy + diagR * d), m_orangeBrush, 1.8f, m_dotStyle);
m_rt->DrawLine(D2D1::Point2F(cx + innerGap * d, cy + innerGap * d),
D2D1::Point2F(cx + diagR * d, cy + diagR * d), m_orangeBrush, 1.8f, m_dotStyle);
// 5. Draw 0..5 numbers & FL/FR/BL/BR corner labels
if (m_textFormat) {
for (int i = 0; i <= 5; ++i) {
wchar_t num[4];
swprintf_s(num, L"%d", i);
float dist = (i == 0) ? (maxR * 0.13f) : ((maxR / 5.0f) * i);
// Right, Left, Top, Bottom scale labels
m_rt->DrawText(num, 1, m_textFormat, D2D1::RectF(cx + dist - 10, cy - 18, cx + dist + 10, cy - 2), m_labelBrush);
m_rt->DrawText(num, 1, m_textFormat, D2D1::RectF(cx - dist - 10, cy - 18, cx - dist + 10, cy - 2), m_labelBrush);
if (i > 0) {
m_rt->DrawText(num, 1, m_textFormat, D2D1::RectF(cx - 18, cy - dist - 10, cx - 2, cy - dist + 10), m_labelBrush);
m_rt->DrawText(num, 1, m_textFormat, D2D1::RectF(cx - 18, cy + dist - 10, cx - 2, cy + dist + 10), m_labelBrush);
}
}
float lblDist = maxR * 1.06f * d;
m_rt->DrawText(L"FL", 2, m_textFormat, D2D1::RectF(cx - lblDist - 20, cy - lblDist - 12, cx - lblDist + 20, cy - lblDist + 12), m_labelBrush);
m_rt->DrawText(L"FR", 2, m_textFormat, D2D1::RectF(cx + lblDist - 20, cy - lblDist - 12, cx + lblDist + 20, cy - lblDist + 12), m_labelBrush);
m_rt->DrawText(L"BL", 2, m_textFormat, D2D1::RectF(cx - lblDist - 20, cy + lblDist - 12, cx - lblDist + 20, cy + lblDist + 12), m_labelBrush);
m_rt->DrawText(L"BR", 2, m_textFormat, D2D1::RectF(cx + lblDist - 20, cy + lblDist - 12, cx + lblDist + 20, cy + lblDist + 12), m_labelBrush);
}
}
if (m_rt->EndDraw() == D2DERR_RECREATE_TARGET) {
DiscardResources();
}
}
HWND m_hwnd = nullptr;
ui_element_config::ptr m_config;
ui_element_instance_callback_ptr m_callback;
visualisation_stream_v2::ptr m_visStream;
ID2D1Factory* m_d2dFactory = nullptr;
IDWriteFactory* m_dwriteFactory = nullptr;
IDWriteTextFormat* m_textFormat = nullptr;
ID2D1HwndRenderTarget* m_rt = nullptr;
ID2D1SolidColorBrush* m_gridBrush = nullptr;
ID2D1SolidColorBrush* m_orangeBrush = nullptr;
ID2D1SolidColorBrush* m_labelBrush = nullptr;
ID2D1StrokeStyle* m_dotStyle = nullptr;
float m_levels[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
};
class QuadScopeElement : public ui_element {
public:
GUID get_guid() override { return g_quadscope_guid; }
GUID get_subclass() override { return ui_element_subclass_playback_visualisation; }
void get_name(pfc::string_base& out) override { out = "Quadraphonic Radar Scope"; }
ui_element_instance_ptr instantiate(HWND parent, ui_element_config::ptr cfg, ui_element_instance_callback_ptr cb) override {
return new service_impl_t(parent, cfg, cb);
}
ui_element_config::ptr get_default_configuration() override {
return ui_element_config::g_create_empty(g_quadscope_guid);
}
ui_element_children_enumerator_ptr enumerate_children(ui_element_config::ptr) override { return nullptr; }
bool get_description(pfc::string_base& out) override {
out = "4-channel FL/FR/BL/BR radar scope matching Scopedraft.";
return true;
}
};
static service_factory_single_t g_quadscope_factory;
} // namespace
