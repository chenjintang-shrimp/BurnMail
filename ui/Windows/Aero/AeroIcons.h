#pragma once

#include <d2d1.h>

#include <cmath>

namespace BurnMail::Aero {

enum class AeroIconKind {
    None = 0,
    Compose,
    Sync,
    Reply,
    MailClosed,
    MailOpen,
    StarOutline,
    StarFilled,
    Folder,
    Inbox,
    Sent,
    Trash,
    Accounts,
    GlassTint,
    Search,
    Check
};

// Hand-crafted Direct2D vector icons styled for Windows 7 / Vista Aero
// (crisp dual-tone fills + clean outlines, zero Unicode glyphs, mathematically centered at (cx, cy)).
inline void DrawAeroIcon(
    ID2D1Factory* factory,
    ID2D1RenderTarget* rt,
    ID2D1SolidColorBrush* brush,
    AeroIconKind kind,
    float cx,
    float cy,
    float size,
    D2D1_COLOR_F primary,
    D2D1_COLOR_F tint
) {
    if (!rt || !brush || kind == AeroIconKind::None) return;
    constexpr float kPi = 3.14159265358979323846f;
    float r = size * 0.5f;

    switch (kind) {
        case AeroIconKind::Compose:
        {
            // Glossy envelope + crisp pen nib overlay
            float hw = r * 0.86f, hh = r * 0.62f;
            D2D1_RECT_F env = D2D1::RectF(cx - hw, cy - hh + 1.0f, cx + hw, cy + hh + 1.0f);
            brush->SetColor(tint);
            rt->FillRectangle(env, brush);
            brush->SetColor(primary);
            rt->DrawRectangle(env, brush, 1.3f);
            rt->DrawLine(D2D1::Point2F(env.left + 1.0f, env.top + 1.0f), D2D1::Point2F(cx, cy + 2.0f), brush, 1.2f);
            rt->DrawLine(D2D1::Point2F(cx, cy + 2.0f), D2D1::Point2F(env.right - 1.0f, env.top + 1.0f), brush, 1.2f);
            // Tiny golden/blue spark on top-right
            brush->SetColor(D2D1::ColorF(0.95f, 0.68f, 0.12f, 1.0f));
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(env.right - 1.5f, env.top + 0.5f), 2.8f, 2.8f), brush);
            break;
        }

        case AeroIconKind::Sync:
        {
            if (!factory) break;
            float rad = r * 0.76f;
            ID2D1PathGeometry* geo = nullptr;
            if (SUCCEEDED(factory->CreatePathGeometry(&geo)) && geo) {
                ID2D1GeometrySink* sink = nullptr;
                if (SUCCEEDED(geo->Open(&sink)) && sink) {
                    float a_start = 45.0f * kPi / 180.0f;
                    float a_end   = -35.0f * kPi / 180.0f;
                    D2D1_POINT_2F p_start = D2D1::Point2F(cx + rad * std::cos(a_start), cy + rad * std::sin(a_start));
                    D2D1_POINT_2F p_end   = D2D1::Point2F(cx + rad * std::cos(a_end),   cy + rad * std::sin(a_end));
                    sink->BeginFigure(p_start, D2D1_FIGURE_BEGIN_HOLLOW);
                    sink->AddArc(D2D1::ArcSegment(p_end, D2D1::SizeF(rad, rad), 0.0f,
                        D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
                    sink->EndFigure(D2D1_FIGURE_END_OPEN);

                    float tangent = a_end + kPi * 0.5f;
                    float w1 = tangent + 140.0f * kPi / 180.0f;
                    float w2 = tangent - 140.0f * kPi / 180.0f;
                    float ah = r * 0.46f;
                    sink->BeginFigure(D2D1::Point2F(p_end.x + ah * std::cos(w1), p_end.y + ah * std::sin(w1)), D2D1_FIGURE_BEGIN_HOLLOW);
                    sink->AddLine(p_end);
                    sink->AddLine(D2D1::Point2F(p_end.x + ah * std::cos(w2), p_end.y + ah * std::sin(w2)));
                    sink->EndFigure(D2D1_FIGURE_END_OPEN);

                    sink->Close();
                    sink->Release();
                    brush->SetColor(primary);
                    rt->DrawGeometry(geo, brush, 1.65f);
                }
                geo->Release();
            }
            break;
        }

        case AeroIconKind::Reply:
        {
            if (!factory) break;
            ID2D1PathGeometry* geo = nullptr;
            if (SUCCEEDED(factory->CreatePathGeometry(&geo)) && geo) {
                ID2D1GeometrySink* sink = nullptr;
                if (SUCCEEDED(geo->Open(&sink)) && sink) {
                    float tip_x = cx - r * 0.80f;
                    float tip_y = cy - r * 0.16f;
                    float head  = r * 0.46f;
                    sink->BeginFigure(D2D1::Point2F(tip_x + head, tip_y - head), D2D1_FIGURE_BEGIN_HOLLOW);
                    sink->AddLine(D2D1::Point2F(tip_x, tip_y));
                    sink->AddLine(D2D1::Point2F(tip_x + head, tip_y + head));
                    sink->EndFigure(D2D1_FIGURE_END_OPEN);

                    sink->BeginFigure(D2D1::Point2F(tip_x + 1.0f, tip_y), D2D1_FIGURE_BEGIN_HOLLOW);
                    sink->AddBezier(D2D1::BezierSegment(
                        D2D1::Point2F(cx + r * 0.58f, tip_y - r * 0.06f),
                        D2D1::Point2F(cx + r * 0.84f, cy + r * 0.18f),
                        D2D1::Point2F(cx + r * 0.70f, cy + r * 0.72f)
                    ));
                    sink->EndFigure(D2D1_FIGURE_END_OPEN);

                    sink->Close();
                    sink->Release();
                    brush->SetColor(primary);
                    rt->DrawGeometry(geo, brush, 1.65f);
                }
                geo->Release();
            }
            break;
        }

        case AeroIconKind::MailClosed:
        case AeroIconKind::MailOpen:
        {
            float hw = r * 0.86f, hh = r * 0.62f;
            D2D1_RECT_F env = D2D1::RectF(cx - hw, cy - hh, cx + hw, cy + hh);
            brush->SetColor(tint);
            rt->FillRectangle(env, brush);
            brush->SetColor(primary);
            rt->DrawRectangle(env, brush, 1.35f);
            if (kind == AeroIconKind::MailClosed) {
                rt->DrawLine(D2D1::Point2F(env.left + 0.5f, env.top + 0.5f), D2D1::Point2F(cx, cy + hh * 0.16f), brush, 1.25f);
                rt->DrawLine(D2D1::Point2F(cx, cy + hh * 0.16f), D2D1::Point2F(env.right - 0.5f, env.top + 0.5f), brush, 1.25f);
            } else {
                rt->DrawLine(D2D1::Point2F(env.left + 0.5f, env.bottom - 0.5f), D2D1::Point2F(cx, cy - hh * 0.18f), brush, 1.25f);
                rt->DrawLine(D2D1::Point2F(cx, cy - hh * 0.18f), D2D1::Point2F(env.right - 0.5f, env.bottom - 0.5f), brush, 1.25f);
            }
            break;
        }

        case AeroIconKind::StarOutline:
        case AeroIconKind::StarFilled:
        {
            if (!factory) break;
            ID2D1PathGeometry* geo = nullptr;
            if (SUCCEEDED(factory->CreatePathGeometry(&geo)) && geo) {
                ID2D1GeometrySink* sink = nullptr;
                if (SUCCEEDED(geo->Open(&sink)) && sink) {
                    float ro = r * 0.88f, ri = ro * 0.42f;
                    for (int i = 0; i < 10; ++i) {
                        float ang = -kPi * 0.5f + static_cast<float>(i) * (kPi / 5.0f);
                        float rad = (i % 2 == 0) ? ro : ri;
                        D2D1_POINT_2F pt = D2D1::Point2F(cx + rad * std::cos(ang), cy + rad * std::sin(ang) + r * 0.05f);
                        if (i == 0) sink->BeginFigure(pt, kind == AeroIconKind::StarFilled ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW);
                        else sink->AddLine(pt);
                    }
                    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    sink->Close();
                    sink->Release();
                    if (kind == AeroIconKind::StarFilled) {
                        brush->SetColor(D2D1::ColorF(0.92f, 0.65f, 0.08f, 1.0f));
                        rt->FillGeometry(geo, brush);
                        brush->SetColor(D2D1::ColorF(0.68f, 0.44f, 0.03f, 1.0f));
                        rt->DrawGeometry(geo, brush, 1.0f);
                    } else {
                        brush->SetColor(primary);
                        rt->DrawGeometry(geo, brush, 1.35f);
                    }
                }
                geo->Release();
            }
            break;
        }

        case AeroIconKind::Folder:
        {
            // Classic golden-yellow Windows 7 Aero Folder icon!
            float hw = r * 0.88f, hh = r * 0.68f;
            D2D1_RECT_F tab  = D2D1::RectF(cx - hw, cy - hh, cx - hw * 0.10f, cy - hh * 0.35f);
            D2D1_RECT_F body = D2D1::RectF(cx - hw, cy - hh * 0.45f, cx + hw, cy + hh);
            brush->SetColor(D2D1::ColorF(0.98f, 0.84f, 0.42f, 1.0f));
            rt->FillRoundedRectangle(D2D1::RoundedRect(tab, 1.5f, 1.5f), brush);
            rt->FillRoundedRectangle(D2D1::RoundedRect(body, 1.5f, 1.5f), brush);
            brush->SetColor(D2D1::ColorF(0.76f, 0.58f, 0.16f, 1.0f));
            rt->DrawRoundedRectangle(D2D1::RoundedRect(body, 1.5f, 1.5f), brush, 1.1f);
            break;
        }

        case AeroIconKind::Inbox:
        {
            float hw = r * 0.84f, hh = r * 0.68f;
            D2D1_RECT_F box = D2D1::RectF(cx - hw, cy - hh, cx + hw, cy + hh);
            brush->SetColor(tint);
            rt->FillRoundedRectangle(D2D1::RoundedRect(box, 2.0f, 2.0f), brush);
            brush->SetColor(primary);
            rt->DrawRoundedRectangle(D2D1::RoundedRect(box, 2.0f, 2.0f), brush, 1.35f);
            rt->DrawLine(D2D1::Point2F(box.left + 1.0f, cy + 1.0f), D2D1::Point2F(cx - 2.5f, cy + 1.0f), brush, 1.25f);
            rt->DrawLine(D2D1::Point2F(cx - 2.5f, cy + 1.0f), D2D1::Point2F(cx, cy + 3.8f), brush, 1.25f);
            rt->DrawLine(D2D1::Point2F(cx, cy + 3.8f), D2D1::Point2F(cx + 2.5f, cy + 1.0f), brush, 1.25f);
            rt->DrawLine(D2D1::Point2F(cx + 2.5f, cy + 1.0f), D2D1::Point2F(box.right - 1.0f, cy + 1.0f), brush, 1.25f);
            break;
        }

        case AeroIconKind::Sent:
        {
            if (!factory) break;
            ID2D1PathGeometry* geo = nullptr;
            if (SUCCEEDED(factory->CreatePathGeometry(&geo)) && geo) {
                ID2D1GeometrySink* sink = nullptr;
                if (SUCCEEDED(geo->Open(&sink)) && sink) {
                    sink->BeginFigure(D2D1::Point2F(cx - r * 0.82f, cy - r * 0.64f), D2D1_FIGURE_BEGIN_FILLED);
                    sink->AddLine(D2D1::Point2F(cx + r * 0.86f, cy));
                    sink->AddLine(D2D1::Point2F(cx - r * 0.82f, cy + r * 0.64f));
                    sink->AddLine(D2D1::Point2F(cx - r * 0.46f, cy));
                    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    sink->Close();
                    sink->Release();
                    brush->SetColor(tint);
                    rt->FillGeometry(geo, brush);
                    brush->SetColor(primary);
                    rt->DrawGeometry(geo, brush, 1.25f);
                }
                geo->Release();
            }
            break;
        }

        case AeroIconKind::Trash:
        {
            float hw = r * 0.56f, hh = r * 0.68f;
            brush->SetColor(primary);
            rt->DrawLine(D2D1::Point2F(cx - hw * 1.25f, cy - hh + 2.0f), D2D1::Point2F(cx + hw * 1.25f, cy - hh + 2.0f), brush, 1.35f);
            rt->DrawRectangle(D2D1::RectF(cx - hw, cy - hh + 2.5f, cx + hw, cy + hh), brush, 1.25f);
            rt->DrawLine(D2D1::Point2F(cx - hw * 0.35f, cy - hh + 5.0f), D2D1::Point2F(cx - hw * 0.35f, cy + hh - 2.5f), brush, 1.1f);
            rt->DrawLine(D2D1::Point2F(cx + hw * 0.35f, cy - hh + 5.0f), D2D1::Point2F(cx + hw * 0.35f, cy + hh - 2.5f), brush, 1.1f);
            break;
        }

        case AeroIconKind::Accounts:
        {
            brush->SetColor(tint);
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy - r * 0.32f), r * 0.36f, r * 0.36f), brush);
            brush->SetColor(primary);
            rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy - r * 0.32f), r * 0.36f, r * 0.36f), brush, 1.35f);
            D2D1_RECT_F shoulders = D2D1::RectF(cx - r * 0.72f, cy + r * 0.16f, cx + r * 0.72f, cy + r * 0.80f);
            brush->SetColor(tint);
            rt->FillRoundedRectangle(D2D1::RoundedRect(shoulders, r * 0.45f, r * 0.45f), brush);
            brush->SetColor(primary);
            rt->DrawRoundedRectangle(D2D1::RoundedRect(shoulders, r * 0.45f, r * 0.45f), brush, 1.35f);
            break;
        }

        case AeroIconKind::GlassTint:
        {
            // Glossy Frutiger Aero water/glass droplet orb
            brush->SetColor(tint);
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r * 0.78f, r * 0.78f), brush);
            brush->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.75f));
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx - r * 0.18f, cy - r * 0.28f), r * 0.34f, r * 0.22f), brush);
            brush->SetColor(primary);
            rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r * 0.78f, r * 0.78f), brush, 1.35f);
            break;
        }

        case AeroIconKind::Search:
        {
            float rad = r * 0.56f;
            float gx = cx - r * 0.16f, gy = cy - r * 0.16f;
            brush->SetColor(primary);
            rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(gx, gy), rad, rad), brush, 1.5f);
            rt->DrawLine(D2D1::Point2F(gx + rad * 0.72f, gy + rad * 0.72f),
                         D2D1::Point2F(cx + r * 0.78f, cy + r * 0.78f), brush, 1.75f);
            break;
        }

        case AeroIconKind::Check:
        {
            if (!factory) break;
            ID2D1PathGeometry* geo = nullptr;
            if (SUCCEEDED(factory->CreatePathGeometry(&geo)) && geo) {
                ID2D1GeometrySink* sink = nullptr;
                if (SUCCEEDED(geo->Open(&sink)) && sink) {
                    sink->BeginFigure(D2D1::Point2F(cx - r * 0.62f, cy + r * 0.05f), D2D1_FIGURE_BEGIN_HOLLOW);
                    sink->AddLine(D2D1::Point2F(cx - r * 0.14f, cy + r * 0.54f));
                    sink->AddLine(D2D1::Point2F(cx + r * 0.68f, cy - r * 0.48f));
                    sink->EndFigure(D2D1_FIGURE_END_OPEN);
                    sink->Close();
                    sink->Release();
                    brush->SetColor(primary);
                    rt->DrawGeometry(geo, brush, 1.9f);
                }
                geo->Release();
            }
            break;
        }

        default:
            break;
    }
}

} // namespace BurnMail::Aero
