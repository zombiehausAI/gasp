using System.Collections.Concurrent;
using System.Net;
using System.Text;
using Gasp.Admin;
using Microsoft.AspNetCore.Builder;
using Microsoft.AspNetCore.Http;

namespace Gasp.Daemon.Admin {
    /// <summary>
    /// Every request to the remote console must carry a valid API key: an X-Gasp-Key or
    /// "Authorization: Bearer" header, or the session cookie set by /_gasp/login.
    /// There is no localhost exemption.
    /// </summary>
    public static class AdminAuth {
        public const string Cookie = "gasp_key";
        public const string HeaderName = "X-Gasp-Key";
        private static readonly ConcurrentDictionary<string, (int Fails, DateTime Last)> Failures = new();

        public static void Use(WebApplication app, ApiKeyStore keys, bool tls) {
            app.Use(async (ctx, next) => {
                string path = ctx.Request.Path.Value ?? "/";

                if (path == "/_gasp/health") {
                    ctx.Response.ContentType = "application/json";
                    await ctx.Response.WriteAsync("{\"gasp\":true,\"auth\":\"api-key\"}");
                    return;
                }
                if (path == "/_gasp/login") { await Login(ctx, keys, tls); return; }
                if (path == "/_gasp/logout") {
                    ctx.Response.Cookies.Delete(Cookie);
                    ctx.Response.Redirect("/_gasp/login");
                    return;
                }

                var who = keys.Validate(Presented(ctx));
                if (who != null) {
                    if (path == "/_gasp/whoami") {
                        ctx.Response.ContentType = "application/json";
                        string ver = typeof(AdminAuth).Assembly.GetName().Version?.ToString(3) ?? "";
                        await ctx.Response.WriteAsync(System.Text.Json.JsonSerializer.Serialize(new { gasp = true, key = who.Name, version = ver }));
                        return;
                    }
                    await next();
                    return;
                }

                bool wantsHtml = ctx.Request.Headers.Accept.ToString().Contains("text/html") && !path.StartsWith("/_blazor");
                if (wantsHtml) { ctx.Response.Redirect("/_gasp/login"); return; }
                ctx.Response.StatusCode = StatusCodes.Status401Unauthorized;
                await ctx.Response.WriteAsync("API key required");
            });
        }

        private static string? Presented(HttpContext ctx) {
            if (ctx.Request.Headers.TryGetValue(HeaderName, out var h) && h.Count > 0) return h[0];
            string auth = ctx.Request.Headers.Authorization.ToString();
            if (auth.StartsWith("Bearer ", StringComparison.OrdinalIgnoreCase)) return auth[7..].Trim();
            return ctx.Request.Cookies.TryGetValue(Cookie, out var c) ? c : null;
        }

        private static async Task Login(HttpContext ctx, ApiKeyStore keys, bool tls) {
            string ip = ctx.Connection.RemoteIpAddress?.ToString() ?? "?";
            string? key = ctx.Request.Query["key"].FirstOrDefault();
            if (key == null && ctx.Request.HasFormContentType) key = (await ctx.Request.ReadFormAsync())["key"].FirstOrDefault();

            if (string.IsNullOrEmpty(key)) { await Page(ctx, null); return; }

            // Slow down guessing: back off after repeated failures from one address.
            if (Failures.TryGetValue(ip, out var f) && f.Fails >= 5 && (DateTime.UtcNow - f.Last).TotalMinutes < 5)
                await Task.Delay(Math.Min(f.Fails, 10) * 500);

            if (keys.Validate(key) == null) {
                Failures.AddOrUpdate(ip, (1, DateTime.UtcNow), (_, o) => (o.Fails + 1, DateTime.UtcNow));
                ctx.Response.StatusCode = StatusCodes.Status401Unauthorized;
                await Page(ctx, "That key was not accepted.");
                return;
            }
            Failures.TryRemove(ip, out _);
            ctx.Response.Cookies.Append(Cookie, key, new CookieOptions {
                HttpOnly = true, Secure = tls, SameSite = SameSiteMode.Strict,
                Expires = DateTimeOffset.UtcNow.AddDays(30), Path = "/"
            });
            ctx.Response.Redirect("/");
        }

        private static async Task Page(HttpContext ctx, string? error) {
            ctx.Response.ContentType = "text/html; charset=utf-8";
            string err = error == null ? "" : $"<p style='color:#ff6b6b'>{WebUtility.HtmlEncode(error)}</p>";
            await ctx.Response.WriteAsync($@"<!DOCTYPE html><html><head><meta charset='utf-8'><title>gasp</title>
<meta name='viewport' content='width=device-width,initial-scale=1'></head>
<body style='background:#121212;color:#ddd;font-family:sans-serif;display:grid;place-items:center;height:100vh;margin:0'>
<form method='post' action='/_gasp/login' style='width:340px'>
<h2 style='margin:0 0 4px'>gasp</h2><p style='color:#888;margin:0 0 16px'>Enter an API key to open this console.</p>{err}
<input name='key' type='password' autofocus autocomplete='off' placeholder='gasp_…' style='width:100%;box-sizing:border-box;padding:10px;background:#1e1e1e;color:#eee;border:1px solid #333;border-radius:6px'>
<button style='margin-top:12px;width:100%;padding:10px;background:#00d2ff;color:#000;border:0;border-radius:6px;font-weight:700'>Connect</button>
</form></body></html>", System.Text.Encoding.UTF8);
        }
    }
}
