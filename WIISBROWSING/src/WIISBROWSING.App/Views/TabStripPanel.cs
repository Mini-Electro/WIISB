using System.Globalization;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Data;
using WIISBROWSING.App.Models;

namespace WIISBROWSING.App.Views;

/// <summary>
/// Lays out the tabs along the top: they share the width equally, grow no wider than a comfortable size and shrink as more are
/// opened, so every tab stays reachable without scrolling. Pinned tabs are a fixed small square.
/// </summary>
public sealed class TabStripPanel : Panel
{
    private const double Widest = 232, Narrowest = 30, PinnedWidth = 42;

    private static bool IsPinned(UIElement child) => (child as FrameworkElement)?.DataContext is BrowserTab { IsPinned: true };

    private double TabWidth(double available)
    {
        int pinned = 0, others = 0;
        foreach (UIElement child in InternalChildren) { if (IsPinned(child)) pinned++; else others++; }
        if (others == 0) return Widest;
        if (double.IsInfinity(available)) return Widest;
        return Math.Clamp(Math.Floor((available - pinned * PinnedWidth) / others), Narrowest, Widest);
    }

    protected override Size MeasureOverride(Size availableSize)
    {
        double width = TabWidth(availableSize.Width), total = 0, height = 0;
        foreach (UIElement child in InternalChildren)
        {
            double w = IsPinned(child) ? PinnedWidth : width;
            child.Measure(new Size(w, availableSize.Height));
            total += w;
            height = Math.Max(height, child.DesiredSize.Height);
        }
        return new Size(double.IsInfinity(availableSize.Width) ? total : Math.Min(total, availableSize.Width), height);
    }

    protected override Size ArrangeOverride(Size finalSize)
    {
        double width = TabWidth(finalSize.Width), x = 0;
        foreach (UIElement child in InternalChildren)
        {
            double w = IsPinned(child) ? PinnedWidth : width;
            child.Arrange(new Rect(x, 0, w, finalSize.Height));
            x += w;
        }
        return finalSize;
    }
}

/// <summary>True when a tab has become too narrow to hold a close button as well as its icon and title.</summary>
public sealed class NarrowTabConverter : IValueConverter
{
    public object Convert(object value, Type targetType, object parameter, CultureInfo culture) => value is double w && w > 0 && w < 96;
    public object ConvertBack(object value, Type targetType, object parameter, CultureInfo culture) => Binding.DoNothing;
}
