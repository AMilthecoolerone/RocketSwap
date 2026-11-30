using System.Windows;
using System.Windows.Controls;
using Control = System.Windows.Controls.Control;

namespace RLInputOverlay.Controls;

// The unified XAML already references this optional strip. Keeping a lightweight
// control here prevents that view from breaking builds when history is disabled.
public sealed class InputHistoryStrip : Control
{
    static InputHistoryStrip()
    {
        DefaultStyleKeyProperty.OverrideMetadata(typeof(InputHistoryStrip), new FrameworkPropertyMetadata(typeof(InputHistoryStrip)));
    }
}

