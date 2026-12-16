namespace Gasp.Linux {
    public class WindowInfo {
        public nint Handle { get; set; }
        public uint ProcessId { get; set; }
        public string Title { get; set; } = string.Empty;
        public string ProcessName { get; set; } = string.Empty;
        public bool IsPlayingAudio { get; set; } = true;

        public string DisplayName => string.IsNullOrWhiteSpace(Title)
            ? $"{ProcessName} (PID: {ProcessId})"
            : $"{Title} — {ProcessName} (PID: {ProcessId})";
    }
}
