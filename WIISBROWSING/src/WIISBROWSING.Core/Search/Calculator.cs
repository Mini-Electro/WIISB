using System.Globalization;
using System.Text.RegularExpressions;

namespace WIISBROWSING.Core.Search;

/// <summary>
/// The "instant answer" calculator of WIISB Search. A small recursive-descent parser — nothing is ever evaluated as code.
/// It only answers when the text clearly is arithmetic (a number and an operator or function), so "iphone 15" or "2024" are left alone.
/// </summary>
public static partial class Calculator
{
    [GeneratedRegex(@"^\s*(-?\d+(?:[.,]\d+)?)\s*%\s*of\s*(-?\d+(?:[.,]\d+)?)\s*$", RegexOptions.IgnoreCase)]
    private static partial Regex PercentOf();

    [GeneratedRegex(@"[A-Za-z]+")]
    private static partial Regex Words();

    private static readonly HashSet<string> Functions = new(StringComparer.OrdinalIgnoreCase)
        { "sqrt", "sin", "cos", "tan", "asin", "acos", "atan", "ln", "log", "abs", "round", "floor", "ceil", "exp" };
    private static readonly HashSet<string> Constants = new(StringComparer.OrdinalIgnoreCase) { "pi", "e" };

    /// <summary>The value of the expression as display text (e.g. "12", "3.14159265"), or null when the text isn't arithmetic.</summary>
    public static string? TryAnswer(string? text, out string expression)
    {
        expression = "";
        if (string.IsNullOrWhiteSpace(text) || text.Length > 120) return null;
        text = text.Trim().TrimEnd('=').Trim();

        var pct = PercentOf().Match(text);
        if (pct.Success)
        {
            if (!double.TryParse(pct.Groups[1].Value.Replace(',', '.'), NumberStyles.Float, CultureInfo.InvariantCulture, out var p)) return null;
            if (!double.TryParse(pct.Groups[2].Value.Replace(',', '.'), NumberStyles.Float, CultureInfo.InvariantCulture, out var of)) return null;
            expression = $"{pct.Groups[1].Value}% of {pct.Groups[2].Value}";
            return Format(p / 100.0 * of);
        }

        var norm = text.Replace('×', '*').Replace('÷', '/').Replace('−', '-').Replace("**", "^");
        // A word that is neither a function nor a constant means this is a search, not a sum.
        foreach (Match w in Words().Matches(norm))
            if (!Functions.Contains(w.Value) && !Constants.Contains(w.Value)) return null;
        if (!norm.Any(char.IsDigit) && !Constants.Any(c => norm.Contains(c, StringComparison.OrdinalIgnoreCase))) return null;
        bool hasOperator = norm.Skip(1).Any(c => c is '+' or '-' or '*' or '/' or '^' or '%') || Functions.Any(f => norm.Contains(f + "(", StringComparison.OrdinalIgnoreCase));
        if (!hasOperator) return null;

        try
        {
            var value = new Parser(norm).Evaluate();
            if (double.IsNaN(value) || double.IsInfinity(value)) return null;
            expression = text;
            return Format(value);
        }
        catch (FormatException) { return null; }
    }

    public static string Format(double v)
    {
        if (Math.Abs(v) < 1e-12) return "0";
        var abs = Math.Abs(v);
        if (abs >= 1e15 || abs < 1e-6) return v.ToString("0.#########E+0", CultureInfo.InvariantCulture);
        var s = Math.Round(v, 10).ToString("#,0.##########", CultureInfo.InvariantCulture);
        return s;
    }

    private sealed class Parser
    {
        private readonly string _s;
        private int _i;
        public Parser(string s) { _s = s; }

        public double Evaluate()
        {
            var v = Expr();
            Skip();
            if (_i != _s.Length) throw new FormatException("unexpected text");
            return v;
        }

        private void Skip() { while (_i < _s.Length && char.IsWhiteSpace(_s[_i])) _i++; }
        private bool Eat(char c) { Skip(); if (_i < _s.Length && _s[_i] == c) { _i++; return true; } return false; }

        private double Expr()
        {
            var v = Term();
            while (true)
            {
                if (Eat('+')) v += Term();
                else if (Eat('-')) v -= Term();
                else return v;
            }
        }

        private double Term()
        {
            var v = Power();
            while (true)
            {
                if (Eat('*')) v *= Power();
                else if (Eat('/')) { var d = Power(); if (d == 0) throw new FormatException("divide by zero"); v /= d; }
                else if (Eat('%')) { var d = Power(); if (d == 0) throw new FormatException("modulo zero"); v %= d; }
                else return v;
            }
        }

        private double Power()
        {
            var b = Unary();
            if (Eat('^')) return Math.Pow(b, Power());   // right-associative
            return b;
        }

        private double Unary()
        {
            if (Eat('-')) return -Unary();
            if (Eat('+')) return Unary();
            return Primary();
        }

        private double Primary()
        {
            Skip();
            if (Eat('('))
            {
                var v = Expr();
                if (!Eat(')')) throw new FormatException("missing )");
                return v;
            }
            if (_i < _s.Length && (char.IsDigit(_s[_i]) || _s[_i] == '.')) return Number();
            if (_i < _s.Length && char.IsLetter(_s[_i]))
            {
                int start = _i;
                while (_i < _s.Length && char.IsLetter(_s[_i])) _i++;
                var name = _s[start.._i].ToLowerInvariant();
                if (name == "pi") return Math.PI;
                if (name == "e") return Math.E;
                if (!Eat('(')) throw new FormatException("function needs (");
                var arg = Expr();
                if (!Eat(')')) throw new FormatException("missing )");
                return name switch
                {
                    "sqrt" => arg < 0 ? throw new FormatException("sqrt of negative") : Math.Sqrt(arg),
                    "sin" => Math.Sin(arg), "cos" => Math.Cos(arg), "tan" => Math.Tan(arg),
                    "asin" => Math.Asin(arg), "acos" => Math.Acos(arg), "atan" => Math.Atan(arg),
                    "ln" => arg <= 0 ? throw new FormatException("ln of non-positive") : Math.Log(arg),
                    "log" => arg <= 0 ? throw new FormatException("log of non-positive") : Math.Log10(arg),
                    "abs" => Math.Abs(arg), "round" => Math.Round(arg, MidpointRounding.AwayFromZero),
                    "floor" => Math.Floor(arg), "ceil" => Math.Ceiling(arg), "exp" => Math.Exp(arg),
                    _ => throw new FormatException("unknown function"),
                };
            }
            throw new FormatException("expected a value");
        }

        private double Number()
        {
            Skip();
            int start = _i;
            while (_i < _s.Length && (char.IsDigit(_s[_i]) || _s[_i] == '.')) _i++;
            if (!double.TryParse(_s.AsSpan(start, _i - start), NumberStyles.Float, CultureInfo.InvariantCulture, out var v)) throw new FormatException("bad number");
            return v;
        }
    }
}
