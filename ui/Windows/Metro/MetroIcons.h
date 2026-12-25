#pragma once

#include <d2d1.h>

#include <cmath>

namespace BurnMail::Metro {

enum class MetroIconKind {
    None = 0,
    BackArrow,
    Sync,
    Plus,
    Reply,
    MailClosed,
    MailOpen,
    StarOutline,
    StarFilled,
    Sun,
    Moon,
    Gear,
    Ellipsis,
    Check,
    Search,
    Hamburger,
    Close,
    Eye,
    Phone
};

// Pure Direct2D vector icons (hand-crafted SVG-grade path geometry, zero Unicode glyphs,
// zero ClearType RGB fringing, mathematically centered at (cx, cy) at any DPI).
inline void DrawMetroIcon(
    ID2D1Factory* factory,
    ID2D1RenderTarget* rt,
    ID2D1SolidColorBrush* brush,
    MetroIconKind kind,
    float cx,
    float cy,
    float size,
    float stroke_w = 1.8f
) {
    if (!rt || !brush || kind == MetroIconKind::None) return;
    constexpr float kPi = 3.14159265358979323846f;
    float r = size * 0.5f;

    switch (kind) {
        case MetroIconKind::Plus:
        {
            rt->DrawLine(D2D1::Point2F(cx - r * 0.78f, cy), D2D1::Point2F(cx + r * 0.78f, cy), brush, stroke_w);
            rt->DrawLine(D2D1::Point2F(cx, cy - r * 0.78f), D2D1::Point2F(cx, cy + r * 0.78f), brush, stroke_w);
            break;
        }

        case MetroIconKind::Ellipsis:
        {
            float dot_r = std::max(1.5f, size * 0.11f);
            float gap = size * 0.34f;
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx - gap, cy), dot_r, dot_r), brush);
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx,       cy), dot_r, dot_r), brush);
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + gap, cy), dot_r, dot_r), brush);
            break;
        }

        case MetroIconKind::BackArrow:
        {
            // Authentic Windows 8 Settings Charm back arrow centered inside circle
            float left = cx - r * 0.72f;
            float right = cx + r * 0.76f;
            float head = r * 0.54f;
            rt->DrawLine(D2D1::Point2F(left + 1.0f, cy), D2D1::Point2F(right, cy), brush, stroke_w);
            if (factory) {
                ID2D1PathGeometry* geo = nullptr;
                if (SUCCEEDED(factory->CreatePathGeometry(&geo)) && geo) {
                    ID2D1GeometrySink* sink = nullptr;
                    if (SUCCEEDED(geo->Open(&sink)) && sink) {
                        sink->BeginFigure(D2D1::Point2F(left + head, cy - head), D2D1_FIGURE_BEGIN_HOLLOW);
                        sink->AddLine(D2D1::Point2F(left, cy));
                        sink->AddLine(D2D1::Point2F(left + head, cy + head));
                        sink->EndFigure(D2D1_FIGURE_END_OPEN);
                        sink->Close();
                        sink->Release();
                        rt->DrawGeometry(geo, brush, stroke_w);
                    }
                    geo->Release();
                }
            }
            break;
        }

        case MetroIconKind::Check:
        {
            if (!factory) break;
            ID2D1PathGeometry* geo = nullptr;
            if (SUCCEEDED(factory->CreatePathGeometry(&geo)) && geo) {
                ID2D1GeometrySink* sink = nullptr;
                if (SUCCEEDED(geo->Open(&sink)) && sink) {
                    sink->BeginFigure(D2D1::Point2F(cx - r * 0.65f, cy + r * 0.05f), D2D1_FIGURE_BEGIN_HOLLOW);
                    sink->AddLine(D2D1::Point2F(cx - r * 0.16f, cy + r * 0.55f));
                    sink->AddLine(D2D1::Point2F(cx + r * 0.70f, cy - r * 0.48f));
                    sink->EndFigure(D2D1_FIGURE_END_OPEN);
                    sink->Close();
                    sink->Release();
                    rt->DrawGeometry(geo, brush, stroke_w * 1.1f);
                }
                geo->Release();
            }
            break;
        }

        case MetroIconKind::Sync:
        {
            if (!factory) break;
            float rad = r * 0.78f;
            ID2D1PathGeometry* geo = nullptr;
            if (SUCCEEDED(factory->CreatePathGeometry(&geo)) && geo) {
                ID2D1GeometrySink* sink = nullptr;
                if (SUCCEEDED(geo->Open(&sink)) && sink) {
                    // Classic clockwise refresh arc: 45° -> clockwise around 6/9/12 o'clock -> -35° (1:30)
                    float a_start = 45.0f * kPi / 180.0f;
                    float a_end   = -35.0f * kPi / 180.0f;
                    D2D1_POINT_2F p_start = D2D1::Point2F(cx + rad * std::cos(a_start), cy + rad * std::sin(a_start));
                    D2D1_POINT_2F p_end   = D2D1::Point2F(cx + rad * std::cos(a_end),   cy + rad * std::sin(a_end));
                    sink->BeginFigure(p_start, D2D1_FIGURE_BEGIN_HOLLOW);
                    sink->AddArc(D2D1::ArcSegment(
                        p_end,
                        D2D1::SizeF(rad, rad),
                        0.0f,
                        D2D1_SWEEP_DIRECTION_CLOCKWISE,
                        D2D1_ARC_SIZE_LARGE
                    ));
                    sink->EndFigure(D2D1_FIGURE_END_OPEN);

                    // Arrowhead at p_end pointing strictly along clockwise tangent (angle = a_end + 90°)
                    float tangent = a_end + kPi * 0.5f;
                    float w1 = tangent + 140.0f * kPi / 180.0f;
                    float w2 = tangent - 140.0f * kPi / 180.0f;
                    float ah = r * 0.48f;
                    sink->BeginFigure(D2D1::Point2F(p_end.x + ah * std::cos(w1), p_end.y + ah * std::sin(w1)), D2D1_FIGURE_BEGIN_HOLLOW);
                    sink->AddLine(p_end);
                    sink->AddLine(D2D1::Point2F(p_end.x + ah * std::cos(w2), p_end.y + ah * std::sin(w2)));
                    sink->EndFigure(D2D1_FIGURE_END_OPEN);

                    sink->Close();
                    sink->Release();
                    rt->DrawGeometry(geo, brush, stroke_w);
                }
                geo->Release();
            }
            break;
        }

        case MetroIconKind::Reply:
        {
            if (!factory) break;
            ID2D1PathGeometry* geo = nullptr;
            if (SUCCEEDED(factory->CreatePathGeometry(&geo)) && geo) {
                ID2D1GeometrySink* sink = nullptr;
                if (SUCCEEDED(geo->Open(&sink)) && sink) {
                    float tip_x = cx - r * 0.80f;
                    float tip_y = cy - r * 0.16f;
                    float head  = r * 0.46f;
                    // Arrowhead
                    sink->BeginFigure(D2D1::Point2F(tip_x + head, tip_y - head), D2D1_FIGURE_BEGIN_HOLLOW);
                    sink->AddLine(D2D1::Point2F(tip_x, tip_y));
                    sink->AddLine(D2D1::Point2F(tip_x + head, tip_y + head));
                    sink->EndFigure(D2D1_FIGURE_END_OPEN);

                    // Smooth curved tail sweeping right & down
                    sink->BeginFigure(D2D1::Point2F(tip_x + 1.0f, tip_y), D2D1_FIGURE_BEGIN_HOLLOW);
                    sink->AddBezier(D2D1::BezierSegment(
                        D2D1::Point2F(cx + r * 0.60f, tip_y - r * 0.06f),
                        D2D1::Point2F(cx + r * 0.86f, cy + r * 0.18f),
                        D2D1::Point2F(cx + r * 0.72f, cy + r * 0.72f)
                    ));
                    sink->EndFigure(D2D1_FIGURE_END_OPEN);

                    sink->Close();
                    sink->Release();
                    rt->DrawGeometry(geo, brush, stroke_w);
                }
                geo->Release();
            }
            break;
        }

        case MetroIconKind::MailClosed:
        case MetroIconKind::MailOpen:
        {
            float hw = r * 0.88f;
            float hh = r * 0.64f;
            D2D1_RECT_F env = D2D1::RectF(cx - hw, cy - hh, cx + hw, cy + hh);
            rt->DrawRectangle(env, brush, stroke_w * 0.92f);
            if (factory) {
                ID2D1PathGeometry* geo = nullptr;
                if (SUCCEEDED(factory->CreatePathGeometry(&geo)) && geo) {
                    ID2D1GeometrySink* sink = nullptr;
                    if (SUCCEEDED(geo->Open(&sink)) && sink) {
                        if (kind == MetroIconKind::MailClosed) {
                            sink->BeginFigure(D2D1::Point2F(env.left + 0.5f, env.top + 0.5f), D2D1_FIGURE_BEGIN_HOLLOW);
                            sink->AddLine(D2D1::Point2F(cx, cy + hh * 0.15f));
                            sink->AddLine(D2D1::Point2F(env.right - 0.5f, env.top + 0.5f));
                        } else {
                            sink->BeginFigure(D2D1::Point2F(env.left + 0.5f, env.bottom - 0.5f), D2D1_FIGURE_BEGIN_HOLLOW);
                            sink->AddLine(D2D1::Point2F(cx, cy - hh * 0.18f));
                            sink->AddLine(D2D1::Point2F(env.right - 0.5f, env.bottom - 0.5f));
                        }
                        sink->EndFigure(D2D1_FIGURE_END_OPEN);
                        sink->Close();
                        sink->Release();
                        rt->DrawGeometry(geo, brush, stroke_w * 0.88f);
                    }
                    geo->Release();
                }
            }
            break;
        }

        case MetroIconKind::StarOutline:
        case MetroIconKind::StarFilled:
        {
            if (!factory) break;
            ID2D1PathGeometry* geo = nullptr;
            if (SUCCEEDED(factory->CreatePathGeometry(&geo)) && geo) {
                ID2D1GeometrySink* sink = nullptr;
                if (SUCCEEDED(geo->Open(&sink)) && sink) {
                    float ro = r * 0.88f;
                    float ri = ro * 0.42f;
                    for (int i = 0; i < 10; ++i) {
                        float ang = -kPi * 0.5f + static_cast<float>(i) * (kPi / 5.0f);
                        float rad = (i % 2 == 0) ? ro : ri;
                        D2D1_POINT_2F pt = D2D1::Point2F(cx + rad * std::cos(ang), cy + rad * std::sin(ang) + r * 0.05f);
                        if (i == 0) {
                            sink->BeginFigure(pt, kind == MetroIconKind::StarFilled ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW);
                        } else {
                            sink->AddLine(pt);
                        }
                    }
                    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    sink->Close();
                    sink->Release();
                    if (kind == MetroIconKind::StarFilled) {
                        rt->FillGeometry(geo, brush);
                    } else {
                        rt->DrawGeometry(geo, brush, stroke_w * 0.9f);
                    }
                }
                geo->Release();
            }
            break;
        }

        case MetroIconKind::Sun:
        {
            float core = r * 0.42f;
            rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), core, core), brush, stroke_w);
            float r0 = r * 0.64f;
            float r1 = r * 0.92f;
            for (int i = 0; i < 8; ++i) {
                float ang = static_cast<float>(i) * (kPi * 0.25f);
                rt->DrawLine(
                    D2D1::Point2F(cx + r0 * std::cos(ang), cy + r0 * std::sin(ang)),
                    D2D1::Point2F(cx + r1 * std::cos(ang), cy + r1 * std::sin(ang)),
                    brush, stroke_w * 0.9f
                );
            }
            break;
        }

        case MetroIconKind::Moon:
        {
            if (!factory) break;
            // Clean filled crescent moon centered visually at (cx, cy)
            float rad = r * 0.80f;
            ID2D1PathGeometry* geo = nullptr;
            if (SUCCEEDED(factory->CreatePathGeometry(&geo)) && geo) {
                ID2D1GeometrySink* sink = nullptr;
                if (SUCCEEDED(geo->Open(&sink)) && sink) {
                    D2D1_POINT_2F top_p = D2D1::Point2F(cx + rad * 0.20f, cy - rad * 0.94f);
                    D2D1_POINT_2F bot_p = D2D1::Point2F(cx + rad * 0.82f, cy + rad * 0.48f);
                    sink->BeginFigure(top_p, D2D1_FIGURE_BEGIN_FILLED);
                    sink->AddArc(D2D1::ArcSegment(
                        bot_p,
                        D2D1::SizeF(rad, rad),
                        0.0f,
                        D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE,
                        D2D1_ARC_SIZE_LARGE
                    ));
                    sink->AddArc(D2D1::ArcSegment(
                        top_p,
                        D2D1::SizeF(rad * 0.78f, rad * 0.78f),
                        0.0f,
                        D2D1_SWEEP_DIRECTION_CLOCKWISE,
                        D2D1_ARC_SIZE_SMALL
                    ));
                    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    sink->Close();
                    sink->Release();
                    rt->FillGeometry(geo, brush);
                }
                geo->Release();
            }
            break;
        }

        case MetroIconKind::Gear:
        {
            if (!factory) break;
            // Authentic symmetric 8-tooth Windows 8 Settings gear
            ID2D1PathGeometry* geo = nullptr;
            if (SUCCEEDED(factory->CreatePathGeometry(&geo)) && geo) {
                ID2D1GeometrySink* sink = nullptr;
                if (SUCCEEDED(geo->Open(&sink)) && sink) {
                    sink->SetFillMode(D2D1_FILL_MODE_ALTERNATE);
                    constexpr int kTeeth = 8;
                    float ro = r * 0.90f;
                    float rm = r * 0.66f;
                    for (int i = 0; i < kTeeth; ++i) {
                        float base = static_cast<float>(i) * (2.0f * kPi / kTeeth);
                        float a0 = base - 0.16f;
                        float a1 = base + 0.16f;
                        float a2 = base + 0.28f;
                        float a3 = base + (2.0f * kPi / kTeeth) - 0.28f;
                        D2D1_POINT_2F p0 = D2D1::Point2F(cx + ro * std::cos(a0), cy + ro * std::sin(a0));
                        D2D1_POINT_2F p1 = D2D1::Point2F(cx + ro * std::cos(a1), cy + ro * std::sin(a1));
                        D2D1_POINT_2F p2 = D2D1::Point2F(cx + rm * std::cos(a2), cy + rm * std::sin(a2));
                        D2D1_POINT_2F p3 = D2D1::Point2F(cx + rm * std::cos(a3), cy + rm * std::sin(a3));
                        if (i == 0) sink->BeginFigure(p0, D2D1_FIGURE_BEGIN_FILLED);
                        else sink->AddLine(p0);
                        sink->AddLine(p1);
                        sink->AddLine(p2);
                        sink->AddLine(p3);
                    }
                    sink->EndFigure(D2D1_FIGURE_END_CLOSED);

                    // Inner center cutout circle
                    float rh = r * 0.34f;
                    sink->BeginFigure(D2D1::Point2F(cx + rh, cy), D2D1_FIGURE_BEGIN_FILLED);
                    sink->AddArc(D2D1::ArcSegment(
                        D2D1::Point2F(cx - rh, cy), D2D1::SizeF(rh, rh), 0.0f,
                        D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL
                    ));
                    sink->AddArc(D2D1::ArcSegment(
                        D2D1::Point2F(cx + rh, cy), D2D1::SizeF(rh, rh), 0.0f,
                        D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL
                    ));
                    sink->EndFigure(D2D1_FIGURE_END_CLOSED);

                    sink->Close();
                    sink->Release();
                    rt->FillGeometry(geo, brush);
                }
                geo->Release();
            }
            break;
        }

        case MetroIconKind::Search:
        {
            float rad = r * 0.56f;
            float ox = cx - r * 0.16f;
            float oy = cy - r * 0.16f;
            rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(ox, oy), rad, rad), brush, stroke_w);
            float d = rad * 0.72f;
            rt->DrawLine(D2D1::Point2F(ox + d, oy + d), D2D1::Point2F(cx + r * 0.80f, cy + r * 0.80f), brush, stroke_w * 1.05f);
            break;
        }

        case MetroIconKind::Hamburger:
        {
            float hw = r * 0.78f;
            float dy = r * 0.50f;
            rt->DrawLine(D2D1::Point2F(cx - hw, cy - dy), D2D1::Point2F(cx + hw, cy - dy), brush, stroke_w);
            rt->DrawLine(D2D1::Point2F(cx - hw, cy),      D2D1::Point2F(cx + hw, cy),      brush, stroke_w);
            rt->DrawLine(D2D1::Point2F(cx - hw, cy + dy), D2D1::Point2F(cx + hw, cy + dy), brush, stroke_w);
            break;
        }

        case MetroIconKind::Close:
        {
            float d = r * 0.62f;
            rt->DrawLine(D2D1::Point2F(cx - d, cy - d), D2D1::Point2F(cx + d, cy + d), brush, stroke_w);
            rt->DrawLine(D2D1::Point2F(cx + d, cy - d), D2D1::Point2F(cx - d, cy + d), brush, stroke_w);
            break;
        }

        case MetroIconKind::Eye:
        {
            if (factory) {
                ID2D1PathGeometry* geo = nullptr;
                if (SUCCEEDED(factory->CreatePathGeometry(&geo)) && geo) {
                    ID2D1GeometrySink* sink = nullptr;
                    if (SUCCEEDED(geo->Open(&sink)) && sink) {
                        float hw = r * 0.88f;
                        float hh = r * 0.62f;
                        sink->BeginFigure(D2D1::Point2F(cx - hw, cy), D2D1_FIGURE_BEGIN_HOLLOW);
                        sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(cx, cy - hh * 1.45f), D2D1::Point2F(cx + hw, cy)));
                        sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(cx, cy + hh * 1.45f), D2D1::Point2F(cx - hw, cy)));
                        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                        sink->Close();
                        sink->Release();
                        rt->DrawGeometry(geo, brush, stroke_w * 0.92f);
                    }
                    geo->Release();
                }
            }
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r * 0.28f, r * 0.28f), brush);
            break;
        }

        case MetroIconKind::Phone:
        {
            float hw = r * 0.56f;
            float hh = r * 0.86f;
            rt->DrawRectangle(D2D1::RectF(cx - hw, cy - hh, cx + hw, cy + hh), brush, stroke_w * 0.92f);
            rt->DrawLine(D2D1::Point2F(cx - hw + 1.0f, cy + hh * 0.58f), D2D1::Point2F(cx + hw - 1.0f, cy + hh * 0.58f), brush, stroke_w * 0.72f);
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy + hh * 0.78f), 1.3f, 1.3f), brush);
            break;
        }

        default:
            break;
    }
}

} // namespace BurnMail::Metro
