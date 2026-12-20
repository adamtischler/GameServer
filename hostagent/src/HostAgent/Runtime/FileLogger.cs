using System.Collections.Concurrent;
using System.Text;

namespace HostAgent.Runtime;

/// <summary>
/// Minimal daily log file: data/logs/agent-YYYYMMDD.log, last 7 days kept.
/// The agent runs without a console, so this is where to look when something is off.
/// </summary>
public sealed class FileLoggerProvider : ILoggerProvider
{
    private readonly string _dir;
    private readonly Lock _gate = new();
    private readonly ConcurrentDictionary<string, FileLogger> _loggers = new();

    public FileLoggerProvider(string dir)
    {
        _dir = dir;
        Directory.CreateDirectory(dir);
        foreach (var old in Directory.GetFiles(dir, "agent-*.log")
                     .Where(f => File.GetLastWriteTime(f) < DateTime.Now.AddDays(-7)))
        {
            try { File.Delete(old); } catch { /* in use or gone */ }
        }
    }

    public ILogger CreateLogger(string category) =>
        _loggers.GetOrAdd(category, c => new FileLogger(this, c[(c.LastIndexOf('.') + 1)..]));

    internal void Write(string line)
    {
        var path = Path.Combine(_dir, $"agent-{DateTime.Now:yyyyMMdd}.log");
        lock (_gate)
        {
            try { File.AppendAllText(path, line + Environment.NewLine, Encoding.UTF8); }
            catch { /* never let logging break the agent */ }
        }
    }

    public void Dispose() { }

    private sealed class FileLogger(FileLoggerProvider owner, string category) : ILogger
    {
        public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;

        public bool IsEnabled(LogLevel level) => level >= LogLevel.Information;

        public void Log<TState>(LogLevel level, EventId id, TState state, Exception? ex,
            Func<TState, Exception?, string> format)
        {
            if (!IsEnabled(level)) return;
            var line = $"{DateTime.Now:HH:mm:ss.fff} {level.ToString()[..4].ToUpperInvariant()} {category}: {format(state, ex)}";
            if (ex is not null) line += Environment.NewLine + ex;
            owner.Write(line);
        }
    }
}
