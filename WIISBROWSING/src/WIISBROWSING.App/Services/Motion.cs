using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Animation;
using System.Windows.Media.Effects;
using WIISBROWSING.App.Models;
using WIISBROWSING.App.Views;

namespace WIISBROWSING.App.Services;

/// <summary>
/// The browser's motion: entrances, exits, bounces and panel slides. Every duration is multiplied by the active theme's animation
/// scale and becomes zero under "Reduce motion", so nothing here ever moves for someone who turned animation off.
/// Animations never leave anything behind: transforms are removed when an entrance ends, and a cancelled exit restores the element.
/// </summary>
public static class Motion
{
    private static readonly IEasingFunction EaseOut = Frozen(new CubicEase { EasingMode = EasingMode.EaseOut });
    private static readonly IEasingFunction EaseIn = Frozen(new CubicEase { EasingMode = EasingMode.EaseIn });
    private static readonly IEasingFunction Spring = Frozen(new BackEase { EasingMode = EasingMode.EaseOut, Amplitude = 0.55 });

    private static readonly DependencyProperty PlayedProperty = DependencyProperty.RegisterAttached("Played", typeof(bool), typeof(Motion), new PropertyMetadata(false));
    private static readonly DependencyProperty ClosingProperty = DependencyProperty.RegisterAttached("Closing", typeof(bool), typeof(Motion), new PropertyMetadata(false));

    private static T Frozen<T>(T f) where T : Freezable { f.Freeze(); return f; }

    /// <summary>0 when motion is off; 1 is the normal speed of the theme.</summary>
    public static double Factor => AppHost.Theme is null || AppHost.Theme.ReduceMotion ? 0 : Math.Clamp(AppHost.Theme.Current.AnimationScale, 0, 3);
    public static bool Enabled => Factor > 0.05;
    private static Duration Ms(double ms) => new(TimeSpan.FromMilliseconds(Math.Max(1, ms * Factor)));
    private static TimeSpan Delay(double ms) => TimeSpan.FromMilliseconds(Math.Max(0, ms * Factor));

    /// <summary>Hooks the animations that apply to every list item in the app (new tabs sliding in, command-bar rows rising).</summary>
    public static void Register()
    {
        EventManager.RegisterClassHandler(typeof(ListBoxItem), FrameworkElement.LoadedEvent, new RoutedEventHandler(OnListItemLoaded));
    }

    private static void OnListItemLoaded(object sender, RoutedEventArgs e)
    {
        if (!Enabled || sender is not ListBoxItem item || (bool)item.GetValue(PlayedProperty)) return;
        var owner = ItemsControl.ItemsControlFromItemContainer(item);
        int index = owner?.ItemContainerGenerator.IndexFromContainer(item) ?? 0;
        switch (item)
        {
            // A tab that was just opened (or restored at start-up) slides into its row; in the horizontal strip it pops open.
            case { DataContext: BrowserTab tab } when DateTime.UtcNow - tab.CreatedAt < TimeSpan.FromSeconds(1.5):
                item.SetValue(PlayedProperty, true);
                if (owner?.Name == "StripList") Enter(item, 240, scaleFrom: 0.8, delayMs: Math.Min(index, 8) * 25);
                else Enter(item, 280, dx: -22, delayMs: Math.Min(index, 10) * 28);
                break;
            case { Tag: PaletteItem }:
                item.SetValue(PlayedProperty, true);
                Enter(item, 200, dy: 8, delayMs: Math.Min(index, 9) * 22);
                break;
        }
    }

    /// <summary>Fade in while sliding from (dx,dy) and growing from <paramref name="scaleFrom"/>.</summary>
    public static void Enter(UIElement e, double ms = 240, double dx = 0, double dy = 0, double scaleFrom = 1, double delayMs = 0)
    {
        if (!Enabled || e is null) return;
        var begin = Delay(delayMs);

        e.Opacity = 0;
        var fade = new DoubleAnimation(0, 1, Ms(ms)) { BeginTime = begin, EasingFunction = EaseOut, FillBehavior = FillBehavior.HoldEnd };

        TranslateTransform? move = null;
        ScaleTransform? scale = null;
        if ((dx != 0 || dy != 0 || scaleFrom != 1) && e.RenderTransform is { } rt && rt.Value.IsIdentity && rt.IsFrozen)
        {
            move = new TranslateTransform(dx, dy);
            scale = new ScaleTransform(scaleFrom, scaleFrom);
            e.RenderTransformOrigin = new Point(0.5, 0.5);
            e.RenderTransform = new TransformGroup { Children = { scale, move } };
        }

        fade.Completed += (_, _) =>
        {
            e.BeginAnimation(UIElement.OpacityProperty, null);
            e.Opacity = 1;
            if (move is not null) { e.ClearValue(UIElement.RenderTransformProperty); e.ClearValue(UIElement.RenderTransformOriginProperty); }
        };
        e.BeginAnimation(UIElement.OpacityProperty, fade);

        if (move is not null && scale is not null)
        {
            if (dx != 0) move.BeginAnimation(TranslateTransform.XProperty, new DoubleAnimation(dx, 0, Ms(ms)) { BeginTime = begin, EasingFunction = EaseOut });
            if (dy != 0) move.BeginAnimation(TranslateTransform.YProperty, new DoubleAnimation(dy, 0, Ms(ms)) { BeginTime = begin, EasingFunction = EaseOut });
            if (scaleFrom != 1)
            {
                var grow = new DoubleAnimation(scaleFrom, 1, Ms(ms)) { BeginTime = begin, EasingFunction = Spring };
                scale.BeginAnimation(ScaleTransform.ScaleXProperty, grow);
                scale.BeginAnimation(ScaleTransform.ScaleYProperty, grow.Clone());
            }
        }
    }

    /// <summary>Shrinks and fades a list row away, then runs <paramref name="done"/> (which removes it). A cancelled close restores the row.</summary>
    public static void Collapse(FrameworkElement e, Action done, double ms = 170)
    {
        if (!Enabled || e.ActualHeight < 1 || (bool)e.GetValue(ClosingProperty)) { done(); return; }
        e.SetValue(ClosingProperty, true);
        e.IsHitTestVisible = false;
        double h = e.ActualHeight;
        e.Height = h;
        var height = new DoubleAnimation(h, 0, Ms(ms)) { EasingFunction = EaseIn, FillBehavior = FillBehavior.HoldEnd };
        height.Completed += (_, _) =>
        {
            done();
            // If the row is still there (the close was refused or asked a question first), put it back exactly as it was.
            e.BeginAnimation(FrameworkElement.HeightProperty, null);
            e.BeginAnimation(UIElement.OpacityProperty, null);
            e.ClearValue(FrameworkElement.HeightProperty);
            e.Opacity = 1;
            e.IsHitTestVisible = true;
            e.SetValue(ClosingProperty, false);
        };
        e.BeginAnimation(FrameworkElement.HeightProperty, height);
        e.BeginAnimation(UIElement.OpacityProperty, new DoubleAnimation(1, 0, Ms(ms * 0.8)) { FillBehavior = FillBehavior.HoldEnd });
    }

    /// <summary>A quick "pop": the element swells and settles. Used when something is saved (the bookmark star).</summary>
    public static void Bounce(FrameworkElement e, double peak = 1.45)
    {
        if (!Enabled || e.RenderTransform is not { } rt || !(rt.Value.IsIdentity && rt.IsFrozen)) return;
        var scale = new ScaleTransform(1, 1);
        e.RenderTransformOrigin = new Point(0.5, 0.5);
        e.RenderTransform = scale;
        var frames = new DoubleAnimationUsingKeyFrames { Duration = Ms(420) };
        frames.KeyFrames.Add(new EasingDoubleKeyFrame(peak, KeyTime.FromPercent(0.28), EaseOut));
        frames.KeyFrames.Add(new EasingDoubleKeyFrame(1, KeyTime.FromPercent(1), Spring));
        frames.Completed += (_, _) => { e.ClearValue(UIElement.RenderTransformProperty); e.ClearValue(UIElement.RenderTransformOriginProperty); };
        scale.BeginAnimation(ScaleTransform.ScaleXProperty, frames);
        scale.BeginAnimation(ScaleTransform.ScaleYProperty, frames.Clone());
    }

    /// <summary>A soft accent glow around a field while it has focus (the address bar).</summary>
    public static void Glow(Border target, bool on)
    {
        if (!Enabled) { target.Effect = null; return; }
        if (on)
        {
            var color = (Application.Current.Resources["AccentPrimaryBrush"] as SolidColorBrush)?.Color ?? Colors.MediumPurple;
            var fx = new DropShadowEffect { Color = color, BlurRadius = 0, ShadowDepth = 0, Opacity = 0.55 };
            target.Effect = fx;
            fx.BeginAnimation(DropShadowEffect.BlurRadiusProperty, new DoubleAnimation(0, 16, Ms(240)) { EasingFunction = EaseOut });
        }
        else if (target.Effect is DropShadowEffect fx)
        {
            var off = new DoubleAnimation(fx.BlurRadius, 0, Ms(160)) { EasingFunction = EaseIn };
            off.Completed += (_, _) => { if (!target.IsKeyboardFocusWithin) target.Effect = null; };
            fx.BeginAnimation(DropShadowEffect.BlurRadiusProperty, off);
        }
    }

    /// <summary>Slides a grid column to a new width (side panel opening and closing).</summary>
    public static void SlideColumn(ColumnDefinition col, double to, Action? done = null, double ms = 240)
    {
        double from = col.ActualWidth;
        if (!Enabled || Math.Abs(from - to) < 1)
        {
            col.BeginAnimation(ColumnDefinition.WidthProperty, null);
            col.Width = new GridLength(to);
            done?.Invoke();
            return;
        }
        var anim = new GridLengthAnimation { From = from, To = to, Duration = Ms(ms), EasingFunction = EaseOut, FillBehavior = FillBehavior.HoldEnd };
        anim.Completed += (_, _) =>
        {
            col.BeginAnimation(ColumnDefinition.WidthProperty, null);
            col.Width = new GridLength(to);
            done?.Invoke();
        };
        col.BeginAnimation(ColumnDefinition.WidthProperty, anim);
    }
}

/// <summary>Animates a <see cref="GridLength"/> in pixels (WPF has no built-in one). The values are dependency properties
/// because WPF animates a frozen copy of the timeline, which only carries dependency-property values.</summary>
public sealed class GridLengthAnimation : AnimationTimeline
{
    public static readonly DependencyProperty FromProperty = DependencyProperty.Register(nameof(From), typeof(double), typeof(GridLengthAnimation));
    public static readonly DependencyProperty ToProperty = DependencyProperty.Register(nameof(To), typeof(double), typeof(GridLengthAnimation));
    public static readonly DependencyProperty EasingFunctionProperty = DependencyProperty.Register(nameof(EasingFunction), typeof(IEasingFunction), typeof(GridLengthAnimation));

    public double From { get => (double)GetValue(FromProperty); set => SetValue(FromProperty, value); }
    public double To { get => (double)GetValue(ToProperty); set => SetValue(ToProperty, value); }
    public IEasingFunction? EasingFunction { get => (IEasingFunction?)GetValue(EasingFunctionProperty); set => SetValue(EasingFunctionProperty, value); }

    public override Type TargetPropertyType => typeof(GridLength);
    protected override Freezable CreateInstanceCore() => new GridLengthAnimation();

    public override object GetCurrentValue(object defaultOriginValue, object defaultDestinationValue, AnimationClock animationClock)
    {
        double p = animationClock.CurrentProgress ?? 0;
        if (EasingFunction is { } ease) p = ease.Ease(p);
        return new GridLength(Math.Max(0, From + (To - From) * p), GridUnitType.Pixel);
    }
}
