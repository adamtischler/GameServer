using HostAgent.Core.Config;

namespace HostAgent.Runtime;

/// <summary>
/// Current config, reloaded when config/hostagent.yaml is saved. A broken file is logged and ignored:
/// the last good config stays in effect, so a bad edit never stops the agent.
/// </summary>
public sealed class ConfigHolder : IDisposable
{
    private readonly ILogger<ConfigHolder> _log;
    private readonly FileSystemWatcher? _watcher;
    private Timer? _debounce;

    public AgentPaths Paths { get; }
    public AgentConfig Current { get; private set; }
    public string? LastError { get; private set; }
    public DateTimeOffset LoadedAt { get; private set; } = DateTimeOffset.Now;
    public event Action<AgentConfig>? Changed;

    public ConfigHolder(AgentPaths paths, ILogger<ConfigHolder> log)
    {
        Paths = paths;
        _log = log;
        Current = ConfigLoader.Load(paths.ConfigFile);

        var dir = Path.GetDirectoryName(paths.ConfigFile)!;
        if (Directory.Exists(dir))
        {
            _watcher = new FileSystemWatcher(dir, Path.GetFileName(paths.ConfigFile))
            {
                NotifyFilter = NotifyFilters.LastWrite | NotifyFilters.Size | NotifyFilters.FileName,
                EnableRaisingEvents = true,
            };
            _watcher.Changed += (_, _) => Schedule();
            _watcher.Created += (_, _) => Schedule();
            _watcher.Renamed += (_, _) => Schedule();
        }
    }

    // Editors save in several steps; wait for the file to settle.
    private void Schedule()
    {
        _debounce?.Dispose();
        _debounce = new Timer(_ => Reload(), null, TimeSpan.FromMilliseconds(500), Timeout.InfiniteTimeSpan);
    }

    public void Reload()
    {
        try
        {
            Current = ConfigLoader.Load(Paths.ConfigFile);
            LastError = null;
            LoadedAt = DateTimeOffset.Now;
            _log.LogInformation("Config reloaded from {Path}", Paths.ConfigFile);
            Changed?.Invoke(Current);
        }
        catch (Exception ex)
        {
            LastError = ex.Message;
            _log.LogError("Config file has an error; keeping the previous config. {Error}", ex.Message);
        }
    }

    public void Dispose()
    {
        _watcher?.Dispose();
        _debounce?.Dispose();
    }
}
