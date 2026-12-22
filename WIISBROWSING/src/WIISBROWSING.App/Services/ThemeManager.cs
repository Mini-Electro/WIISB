using System.Windows;
using System.Windows.Media;
using WIISBROWSING.Core.Data;
using WIISBROWSING.Core.Themes;

namespace WIISBROWSING.App.Services;

/// <summary>
/// Turns a <see cref="ThemeDef"/> into WPF resources. Every control bound with DynamicResource follows a theme change
/// at once and without a restart (cross-fading each colour made the whole window stutter).
/// </summary>
public sealed class ThemeManager
{
    private readonly SettingsStore _settings;
    public ThemeDef Current { get; private set; } = ThemeCatalog.Default;
    public event Action<ThemeDef>? Changed;

    public ThemeManager(SettingsStore appSettings)
    {
        _settings = appSettings;
        Apply(Find(_settings.Get(SettingKeys.ThemeId)));
    }

    public IReadOnlyList<ThemeDef> Custom
    {
        get
        {
            var list = _settings.GetJson<List<ThemeDef>>(SettingKeys.CustomThemes) ?? new();
            return list.Where(t => ThemeCatalog.TryValidate(t, out _)).ToList();
        }
    }

    public IEnumerable<ThemeDef> All => ThemeCatalog.BuiltIn.Concat(Custom);

    public ThemeDef Find(string? id) => All.FirstOrDefault(t => t.Id == id) ?? ThemeCatalog.Default;

    public void Select(string id)
    {
        _settings.Set(SettingKeys.ThemeId, id);
        Apply(Find(id));
    }

    public ThemeDef SaveCustom(ThemeDef theme)
    {
        if (!ThemeCatalog.TryValidate(theme, out var err)) throw new ArgumentException(err);
        var list = Custom.ToList();
        if (string.IsNullOrEmpty(theme.Id) || ThemeCatalog.FindBuiltIn(theme.Id) is not null) theme.Id = "custom-" + Guid.NewGuid().ToString("N")[..8];
        theme.BuiltIn = false;
        int i = list.FindIndex(t => t.Id == theme.Id);
        if (i >= 0) list[i] = theme; else list.Add(theme);
        _settings.SetJson(SettingKeys.CustomThemes, list);
        return theme;
    }

    public void DeleteCustom(string id)
    {
        var list = Custom.Where(t => t.Id != id).ToList();
        _settings.SetJson(SettingKeys.CustomThemes, list);
        if (Current.Id == id) Select(ThemeCatalog.Default.Id);
    }

    public bool ReduceMotion { get; set; }

    public void Apply(ThemeDef theme)
    {
        Current = theme;
        var res = Application.Current.Resources;
        foreach (var token in Tokens.All)
        {
            var (a, r, g, b) = ThemeCatalog.ParseColor(theme.Color(token));
            SetBrush(token, Color.FromArgb(a, r, g, b));
        }

        double radius = theme.CornerRadius;
        res["CornerLarge"] = new CornerRadius(radius);
        res["CornerMedium"] = new CornerRadius(Math.Max(0, radius * 0.7));
        res["CornerSmall"] = new CornerRadius(Math.Max(0, radius * 0.45));
        res["CornerTop"] = new CornerRadius(Math.Max(0, radius * 0.7), Math.Max(0, radius * 0.7), 0, 0);
        res["CornerValueLarge"] = radius;
        res["TabItemHeight"] = Math.Round(36 * theme.Density);
        res["TabItemSpacing"] = new Thickness(0, Math.Round(2 * theme.Density), 0, Math.Round(2 * theme.Density));
        res["UiFontFamily"] = new FontFamily(theme.FontFamily + ", Segoe UI Variable Text, Segoe UI");
        res["AnimationFactor"] = ReduceMotion ? 0.0 : theme.AnimationScale;

        Changed?.Invoke(theme);
    }

    private static void SetBrush(string token, Color c)
    {
        var brush = new SolidColorBrush(c);
        brush.Freeze();
        Application.Current.Resources[token + "Brush"] = brush;
    }

    /// <summary>The tokens as CSS custom properties, for the internal pages (wiisb://…).</summary>
    public Dictionary<string, string> CssVariables(ThemeDef? t = null)
    {
        t ??= Current;
        var vars = new Dictionary<string, string>();
        foreach (var token in Tokens.All) vars["--" + Kebab(token)] = t.Color(token);
        vars["--radius"] = t.CornerRadius + "px";
        vars["--font"] = $"'{t.FontFamily}', 'Segoe UI Variable Text', 'Segoe UI', sans-serif";
        vars["--density"] = t.Density.ToString(System.Globalization.CultureInfo.InvariantCulture);
        vars["--anim"] = (ReduceMotion ? 0 : t.AnimationScale).ToString(System.Globalization.CultureInfo.InvariantCulture);
        vars["--scheme"] = t.IsDark ? "dark" : "light";
        return vars;
    }

    private static string Kebab(string s) =>
        string.Concat(s.Select((c, i) => i > 0 && char.IsUpper(c) ? "-" + char.ToLowerInvariant(c) : char.ToLowerInvariant(c).ToString()));
}
