#include "Icons.h"

namespace humscribe::ui
{

namespace
{
    struct IconPaths
    {
        juce::Path stroke;   // drawn as 1.8 px (at 24 px) rounded lines
        juce::Path fill;     // filled shapes
    };

    IconPaths makeIcon (Icon icon)
    {
        IconPaths ip;
        auto& s = ip.stroke;
        auto& f = ip.fill;

        switch (icon)
        {
            case Icon::Record:
                f.addEllipse (5.0f, 5.0f, 14.0f, 14.0f);
                break;

            case Icon::Stop:
                f.addRoundedRectangle (6.0f, 6.0f, 12.0f, 12.0f, 2.0f);
                break;

            case Icon::Play:
                f.startNewSubPath (7.5f, 5.0f);
                f.lineTo (19.0f, 12.0f);
                f.lineTo (7.5f, 19.0f);
                f.closeSubPath();
                break;

            case Icon::Analyze:
            {
                // Waveform turning into note bars: the "audio to notes" idea.
                s.startNewSubPath (3.0f, 12.0f);
                s.lineTo (5.0f, 8.0f);
                s.lineTo (7.0f, 16.0f);
                s.lineTo (9.0f, 10.0f);
                s.lineTo (11.0f, 12.0f);
                f.addRoundedRectangle (13.5f, 6.0f, 7.5f, 3.2f, 1.2f);
                f.addRoundedRectangle (13.5f, 10.4f, 5.0f, 3.2f, 1.2f);
                f.addRoundedRectangle (13.5f, 14.8f, 8.0f, 3.2f, 1.2f);
                break;
            }

            case Icon::Export:
                s.startNewSubPath (12.0f, 4.0f);
                s.lineTo (12.0f, 14.5f);
                s.startNewSubPath (7.5f, 10.5f);
                s.lineTo (12.0f, 15.0f);
                s.lineTo (16.5f, 10.5f);
                s.startNewSubPath (4.5f, 15.0f);
                s.lineTo (4.5f, 19.5f);
                s.lineTo (19.5f, 19.5f);
                s.lineTo (19.5f, 15.0f);
                break;

            case Icon::Folder:
                s.startNewSubPath (3.5f, 18.5f);
                s.lineTo (3.5f, 6.0f);
                s.lineTo (9.0f, 6.0f);
                s.lineTo (11.0f, 8.0f);
                s.lineTo (19.0f, 8.0f);
                s.lineTo (19.0f, 10.5f);
                s.startNewSubPath (3.5f, 18.5f);
                s.lineTo (6.5f, 11.0f);
                s.lineTo (21.0f, 11.0f);
                s.lineTo (18.0f, 18.5f);
                s.closeSubPath();
                break;

            case Icon::Grip:
                for (int r = 0; r < 3; ++r)
                    for (int c = 0; c < 2; ++c)
                        f.addEllipse (8.0f + (float) c * 6.0f, 5.0f + (float) r * 6.0f, 2.6f, 2.6f);
                break;

            case Icon::Undo:
                s.startNewSubPath (9.0f, 5.5f);
                s.lineTo (4.5f, 10.0f);
                s.lineTo (9.0f, 14.5f);
                s.startNewSubPath (4.5f, 10.0f);
                s.lineTo (14.0f, 10.0f);
                s.cubicTo (17.5f, 10.0f, 20.0f, 12.5f, 20.0f, 15.0f);
                s.cubicTo (20.0f, 17.5f, 17.5f, 19.0f, 14.5f, 19.0f);
                s.lineTo (11.0f, 19.0f);
                break;

            case Icon::Redo:
                s.startNewSubPath (15.0f, 5.5f);
                s.lineTo (19.5f, 10.0f);
                s.lineTo (15.0f, 14.5f);
                s.startNewSubPath (19.5f, 10.0f);
                s.lineTo (10.0f, 10.0f);
                s.cubicTo (6.5f, 10.0f, 4.0f, 12.5f, 4.0f, 15.0f);
                s.cubicTo (4.0f, 17.5f, 6.5f, 19.0f, 9.5f, 19.0f);
                s.lineTo (13.0f, 19.0f);
                break;

            case Icon::Help:
                s.addEllipse (3.5f, 3.5f, 17.0f, 17.0f);
                s.startNewSubPath (9.5f, 9.5f);
                s.cubicTo (9.5f, 6.5f, 14.8f, 6.5f, 14.8f, 9.5f);
                s.cubicTo (14.8f, 11.5f, 12.0f, 11.8f, 12.0f, 14.0f);
                f.addEllipse (10.9f, 15.9f, 2.2f, 2.2f);
                break;

            case Icon::FitView:
                s.startNewSubPath (4.0f, 9.0f);  s.lineTo (4.0f, 4.0f);  s.lineTo (9.0f, 4.0f);
                s.startNewSubPath (15.0f, 4.0f); s.lineTo (20.0f, 4.0f); s.lineTo (20.0f, 9.0f);
                s.startNewSubPath (20.0f, 15.0f); s.lineTo (20.0f, 20.0f); s.lineTo (15.0f, 20.0f);
                s.startNewSubPath (9.0f, 20.0f); s.lineTo (4.0f, 20.0f); s.lineTo (4.0f, 15.0f);
                f.addRoundedRectangle (8.0f, 9.0f, 5.0f, 2.4f, 1.0f);
                f.addRoundedRectangle (11.0f, 12.6f, 5.0f, 2.4f, 1.0f);
                break;

            case Icon::Sliders:
                s.startNewSubPath (4.0f, 7.0f);  s.lineTo (20.0f, 7.0f);
                s.startNewSubPath (4.0f, 12.0f); s.lineTo (20.0f, 12.0f);
                s.startNewSubPath (4.0f, 17.0f); s.lineTo (20.0f, 17.0f);
                f.addEllipse (13.0f, 4.5f, 5.0f, 5.0f);
                f.addEllipse (6.0f, 9.5f, 5.0f, 5.0f);
                f.addEllipse (11.0f, 14.5f, 5.0f, 5.0f);
                break;

            case Icon::ChevronRight:
                s.startNewSubPath (9.5f, 6.0f);
                s.lineTo (15.5f, 12.0f);
                s.lineTo (9.5f, 18.0f);
                break;

            case Icon::ChevronDown:
                s.startNewSubPath (6.0f, 9.5f);
                s.lineTo (12.0f, 15.5f);
                s.lineTo (18.0f, 9.5f);
                break;

            case Icon::Close:
                s.startNewSubPath (6.5f, 6.5f);  s.lineTo (17.5f, 17.5f);
                s.startNewSubPath (17.5f, 6.5f); s.lineTo (6.5f, 17.5f);
                break;

            case Icon::Check:
                s.startNewSubPath (5.5f, 12.5f);
                s.lineTo (10.0f, 17.0f);
                s.lineTo (18.5f, 7.5f);
                break;

            case Icon::Warning:
                s.startNewSubPath (12.0f, 4.0f);
                s.lineTo (21.0f, 19.5f);
                s.lineTo (3.0f, 19.5f);
                s.closeSubPath();
                s.startNewSubPath (12.0f, 9.5f);
                s.lineTo (12.0f, 13.5f);
                f.addEllipse (10.9f, 15.4f, 2.2f, 2.2f);
                break;

            case Icon::Info:
                s.addEllipse (3.5f, 3.5f, 17.0f, 17.0f);
                s.startNewSubPath (12.0f, 11.0f);
                s.lineTo (12.0f, 16.5f);
                f.addEllipse (10.9f, 7.2f, 2.2f, 2.2f);
                break;

            case Icon::Mic:
                s.addRoundedRectangle (9.0f, 3.5f, 6.0f, 10.5f, 3.0f);
                s.startNewSubPath (6.0f, 11.0f);
                s.cubicTo (6.0f, 18.0f, 18.0f, 18.0f, 18.0f, 11.0f);
                s.startNewSubPath (12.0f, 17.0f);
                s.lineTo (12.0f, 20.5f);
                break;

            case Icon::Drum:
                s.addEllipse (4.0f, 5.0f, 16.0f, 6.0f);
                s.startNewSubPath (4.0f, 8.0f);
                s.lineTo (4.0f, 16.0f);
                s.cubicTo (4.0f, 20.0f, 20.0f, 20.0f, 20.0f, 16.0f);
                s.lineTo (20.0f, 8.0f);
                break;

            case Icon::Note:
                f.addEllipse (5.0f, 14.5f, 7.0f, 5.5f);
                s.startNewSubPath (11.5f, 17.0f);
                s.lineTo (11.5f, 4.5f);
                s.cubicTo (14.0f, 6.5f, 18.0f, 7.0f, 18.5f, 10.5f);
                break;

            case Icon::Piano:
                s.addRoundedRectangle (3.5f, 4.5f, 17.0f, 15.0f, 2.0f);
                s.startNewSubPath (9.2f, 13.0f);  s.lineTo (9.2f, 19.5f);
                s.startNewSubPath (14.8f, 13.0f); s.lineTo (14.8f, 19.5f);
                f.addRectangle (7.6f, 4.5f, 3.2f, 8.5f);
                f.addRectangle (13.2f, 4.5f, 3.2f, 8.5f);
                break;

            case Icon::Cancel:
                s.addEllipse (3.5f, 3.5f, 17.0f, 17.0f);
                s.startNewSubPath (9.0f, 9.0f);  s.lineTo (15.0f, 15.0f);
                s.startNewSubPath (15.0f, 9.0f); s.lineTo (9.0f, 15.0f);
                break;

            case Icon::Minus:
                s.startNewSubPath (6.0f, 12.0f);
                s.lineTo (18.0f, 12.0f);
                break;

            case Icon::Plus:
                s.startNewSubPath (6.0f, 12.0f);  s.lineTo (18.0f, 12.0f);
                s.startNewSubPath (12.0f, 6.0f);  s.lineTo (12.0f, 18.0f);
                break;

            case Icon::Speaker:
            case Icon::SpeakerOff:
                f.startNewSubPath (4.0f, 9.5f);
                f.lineTo (7.5f, 9.5f);
                f.lineTo (12.0f, 5.5f);
                f.lineTo (12.0f, 18.5f);
                f.lineTo (7.5f, 14.5f);
                f.lineTo (4.0f, 14.5f);
                f.closeSubPath();
                if (icon == Icon::Speaker)
                {
                    s.startNewSubPath (15.0f, 9.0f);
                    s.cubicTo (16.6f, 10.6f, 16.6f, 13.4f, 15.0f, 15.0f);
                    s.startNewSubPath (17.5f, 6.5f);
                    s.cubicTo (21.0f, 9.5f, 21.0f, 14.5f, 17.5f, 17.5f);
                }
                else
                {
                    s.startNewSubPath (15.0f, 9.0f);
                    s.lineTo (21.0f, 15.0f);
                    s.startNewSubPath (21.0f, 9.0f);
                    s.lineTo (15.0f, 15.0f);
                }
                break;

            case Icon::DragOut:   // notes leaving a box: drag the selection out
                s.addRoundedRectangle (3.5f, 8.0f, 12.5f, 12.5f, 2.5f);
                s.startNewSubPath (11.0f, 13.0f);
                s.lineTo (20.5f, 3.5f);
                s.startNewSubPath (14.5f, 3.5f);
                s.lineTo (20.5f, 3.5f);
                s.lineTo (20.5f, 9.5f);
                break;

            case Icon::Copy:
                s.addRoundedRectangle (8.0f, 8.0f, 12.0f, 12.0f, 2.5f);
                s.startNewSubPath (5.0f, 15.5f);
                s.lineTo (4.5f, 15.5f);
                s.cubicTo (4.0f, 15.5f, 4.0f, 15.0f, 4.0f, 14.5f);
                s.lineTo (4.0f, 5.5f);
                s.cubicTo (4.0f, 4.5f, 4.5f, 4.0f, 5.5f, 4.0f);
                s.lineTo (14.5f, 4.0f);
                s.cubicTo (15.0f, 4.0f, 15.5f, 4.0f, 15.5f, 4.5f);
                s.lineTo (15.5f, 5.0f);
                break;

            case Icon::Wand:     // magic wand: automatic correction
                s.startNewSubPath (4.0f, 20.0f);
                s.lineTo (15.0f, 9.0f);
                f.addStar ({ 18.0f, 6.0f }, 4, 1.2f, 3.6f, 0.0f);
                f.addStar ({ 9.0f, 5.0f }, 4, 0.6f, 1.8f, 0.0f);
                f.addStar ({ 19.5f, 14.5f }, 4, 0.6f, 1.8f, 0.0f);
                break;

            case Icon::FullScreen:     // four corners pointing out
                s.startNewSubPath (4.0f, 9.0f);   s.lineTo (4.0f, 4.0f);   s.lineTo (9.0f, 4.0f);
                s.startNewSubPath (15.0f, 4.0f);  s.lineTo (20.0f, 4.0f);  s.lineTo (20.0f, 9.0f);
                s.startNewSubPath (20.0f, 15.0f); s.lineTo (20.0f, 20.0f); s.lineTo (15.0f, 20.0f);
                s.startNewSubPath (9.0f, 20.0f);  s.lineTo (4.0f, 20.0f);  s.lineTo (4.0f, 15.0f);
                break;

            case Icon::ExitFullScreen: // four corners pointing in
                s.startNewSubPath (4.0f, 9.0f);   s.lineTo (9.0f, 9.0f);   s.lineTo (9.0f, 4.0f);
                s.startNewSubPath (15.0f, 4.0f);  s.lineTo (15.0f, 9.0f);  s.lineTo (20.0f, 9.0f);
                s.startNewSubPath (20.0f, 15.0f); s.lineTo (15.0f, 15.0f); s.lineTo (15.0f, 20.0f);
                s.startNewSubPath (9.0f, 20.0f);  s.lineTo (9.0f, 15.0f);  s.lineTo (4.0f, 15.0f);
                break;

            case Icon::Follow:
                s.startNewSubPath (12.0f, 7.0f);
                s.lineTo (12.0f, 21.0f);
                f.startNewSubPath (7.5f, 3.0f);
                f.lineTo (16.5f, 3.0f);
                f.lineTo (12.0f, 8.0f);
                f.closeSubPath();
                s.startNewSubPath (16.0f, 14.0f);
                s.lineTo (20.0f, 14.0f);
                s.startNewSubPath (18.0f, 12.0f);
                s.lineTo (20.0f, 14.0f);
                s.lineTo (18.0f, 16.0f);
                break;
        }

        return ip;
    }
}

void drawIcon (juce::Graphics& g, Icon icon, juce::Rectangle<float> area, juce::Colour colour)
{
    const auto paths = makeIcon (icon);
    const float size = juce::jmin (area.getWidth(), area.getHeight());
    const float scale = size / 24.0f;
    const auto t = juce::AffineTransform::scale (scale)
                       .translated (area.getCentreX() - size * 0.5f, area.getCentreY() - size * 0.5f);

    g.setColour (colour);

    if (! paths.fill.isEmpty())
        g.fillPath (paths.fill, t);

    if (! paths.stroke.isEmpty())
    {
        // Keep strokes at least ~1.3 px so small icons stay crisp and readable.
        const float w = juce::jmax (1.3f, 1.8f * scale);
        g.strokePath (paths.stroke, juce::PathStrokeType (w / scale, juce::PathStrokeType::curved,
                                                          juce::PathStrokeType::rounded), t);
    }
}

} // namespace humscribe::ui
