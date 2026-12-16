using System;
using System.Collections.Generic;
using System.Text.Json.Serialization;

namespace Gasp.Configuration {
    public class WebThemeDefinition {
        [JsonPropertyName("id")]
        public string Id { get; set; } = "";

        [JsonPropertyName("name")]
        public string Name { get; set; } = "";

        [JsonPropertyName("icon")]
        public string Icon { get; set; } = "🎨";

        [JsonPropertyName("description")]
        public string Description { get; set; } = "";

        [JsonPropertyName("accentColor")]
        public string AccentColor { get; set; } = "#00d2ff";

        [JsonPropertyName("isCustom")]
        public bool IsCustom { get; set; } = false;

        [JsonPropertyName("bgDark")]
        public string? BgDark { get; set; }

        [JsonPropertyName("cardBg")]
        public string? CardBg { get; set; }

        [JsonPropertyName("cardBorder")]
        public string? CardBorder { get; set; }

        [JsonPropertyName("cardBorderHover")]
        public string? CardBorderHover { get; set; }

        [JsonPropertyName("headerBg")]
        public string? HeaderBg { get; set; }

        [JsonPropertyName("headerBorder")]
        public string? HeaderBorder { get; set; }

        [JsonPropertyName("inputBg")]
        public string? InputBg { get; set; }

        [JsonPropertyName("textBright")]
        public string? TextBright { get; set; }

        [JsonPropertyName("textMuted")]
        public string? TextMuted { get; set; }

        [JsonPropertyName("textDim")]
        public string? TextDim { get; set; }

        [JsonPropertyName("accentGlow")]
        public string? AccentGlow { get; set; }

        [JsonPropertyName("amberColor")]
        public string? AmberColor { get; set; }

        [JsonPropertyName("playCream")]
        public string? PlayCream { get; set; }

        [JsonPropertyName("cssVariables")]
        public Dictionary<string, string> CssVariables { get; set; } = new(StringComparer.OrdinalIgnoreCase);

        public Dictionary<string, string> GetResolvedCssVariables() {
            var vars = new Dictionary<string, string>(CssVariables, StringComparer.OrdinalIgnoreCase);
            if (!string.IsNullOrEmpty(BgDark)) vars["--bg-dark"] = BgDark;
            if (!string.IsNullOrEmpty(CardBg)) vars["--card-bg"] = CardBg;
            if (!string.IsNullOrEmpty(CardBorder)) vars["--card-border"] = CardBorder;
            if (!string.IsNullOrEmpty(CardBorderHover)) vars["--card-border-hover"] = CardBorderHover;
            if (!string.IsNullOrEmpty(HeaderBg)) vars["--header-bg"] = HeaderBg;
            if (!string.IsNullOrEmpty(HeaderBorder)) vars["--header-border"] = HeaderBorder;
            if (!string.IsNullOrEmpty(InputBg)) vars["--input-bg"] = InputBg;
            if (!string.IsNullOrEmpty(TextBright)) vars["--text-bright"] = TextBright;
            if (!string.IsNullOrEmpty(TextMuted)) vars["--text-muted"] = TextMuted;
            if (!string.IsNullOrEmpty(TextDim)) vars["--text-dim"] = TextDim;
            if (!string.IsNullOrEmpty(AccentColor)) vars["--accent-color"] = AccentColor;
            if (!string.IsNullOrEmpty(AccentGlow)) vars["--accent-glow"] = AccentGlow;
            if (!string.IsNullOrEmpty(AmberColor)) vars["--amber-color"] = AmberColor;
            if (!string.IsNullOrEmpty(PlayCream)) vars["--play-cream"] = PlayCream;
            return vars;
        }

        [JsonIgnore]
        public bool IsLight => Id.Equals("light", StringComparison.OrdinalIgnoreCase) ||
            (!string.IsNullOrEmpty(BgDark) && (BgDark.StartsWith("#f", StringComparison.OrdinalIgnoreCase) || BgDark.StartsWith("#e", StringComparison.OrdinalIgnoreCase)));

        public Dictionary<string, string> GetConsoleCssVariables(string? customAccent = null) {
            var vars = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
            bool isLight = IsLight;

            string bg = BgDark ?? (isLight ? "#f1f3f7" : "#121316");
            string card = CardBg ?? (isLight ? "#ffffff" : "#191b20");
            string border = CardBorder ?? (isLight ? "#d8dee8" : "#262931");
            string borderHover = CardBorderHover ?? (isLight ? "#94a3b8" : "#363b46");
            string text = TextBright ?? (isLight ? "#0f172a" : "#ffffff");
            string muted = TextMuted ?? (isLight ? "#475569" : "#8e95a5");
            string dim = TextDim ?? (isLight ? "#64748b" : "#5f6675");
            string accent = !string.IsNullOrWhiteSpace(customAccent) ? customAccent : (!string.IsNullOrWhiteSpace(AccentColor) ? AccentColor : (isLight ? "#0284c7" : "#00d2ff"));
            string glow = AccentGlow ?? (isLight ? $"0 0 16px {accent}44" : $"0 0 20px {accent}66");
            string header = HeaderBg ?? (isLight ? "#ffffff" : bg);
            string headerBorder = HeaderBorder ?? (isLight ? "#e2e8f0" : border);
            string input = InputBg ?? (isLight ? "#ffffff" : card);

            vars["--bg-main"] = bg;
            vars["--card-bg"] = card;
            vars["--card-bg-gradient"] = isLight ? card : $"linear-gradient(180deg, {card} 0%, {bg} 100%)";
            vars["--card-border"] = border;
            vars["--card-border-hover"] = borderHover;
            vars["--card-shadow"] = isLight ? "0 1px 3px rgba(0, 0, 0, 0.05), 0 1px 2px rgba(0, 0, 0, 0.03)" : "0 4px 20px rgba(0, 0, 0, 0.45)";
            vars["--panel-bg"] = isLight ? "#f8fafc" : "#12141a";
            vars["--panel-border"] = isLight ? "#e2e8f0" : "#232731";
            vars["--panel-sub-bg"] = isLight ? "#ffffff" : "#1a1d26";
            vars["--panel-sub-border"] = isLight ? "#cbd5e1" : "#2d323e";
            vars["--text-main"] = text;
            vars["--text-muted"] = muted;
            vars["--text-sub"] = dim;
            vars["--pill-bg"] = isLight ? "#f1f5f9" : input;
            vars["--pill-border"] = isLight ? "#cbd5e1" : border;
            vars["--input-bg"] = isLight ? "#ffffff" : input;
            vars["--input-border"] = isLight ? "#cbd5e1" : border;
            vars["--accent-blue"] = accent;
            vars["--accent-color"] = accent;
            vars["--accent-glow"] = glow;
            vars["--topbar-bg"] = header;
            vars["--topbar-border"] = headerBorder;
            vars["--meter-box-bg"] = isLight ? "#f8fafc" : "#0f1013";
            vars["--meter-box-border"] = isLight ? "#e2e8f0" : "#22252c";
            vars["--vu-needle-color"] = isLight ? "#0f172a" : "#ffffff";
            vars["--talk-btn-bg"] = isLight ? "radial-gradient(circle at 35% 35%, #ffffff 0%, #f1f5f9 60%, #e2e8f0 100%)" : "radial-gradient(circle at 35% 35%, #353a43 0%, #1c1e23 60%, #131518 100%)";
            vars["--talk-btn-border"] = isLight ? "4px solid #cbd5e1" : "4px solid #2d323b";
            vars["--talk-btn-text"] = isLight ? "#0f172a" : "#e4e7ee";
            vars["--talk-btn-shadow"] = isLight ? "0 6px 18px rgba(0, 0, 0, 0.08), inset 0 2px 4px rgba(255, 255, 255, 0.8)" : "inset 0 2px 4px rgba(255,255,255,0.15), 0 8px 24px rgba(0,0,0,0.6)";

            foreach (var kv in CssVariables) {
                vars[kv.Key] = kv.Value;
            }

            return vars;
        }
    }
}
