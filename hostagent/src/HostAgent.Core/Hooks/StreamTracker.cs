namespace HostAgent.Core.Hooks;

/// <summary>
/// Remembers what the Vibepollo hooks last said. Thread-safe; the HTTP endpoint writes, the agent loop reads.
/// </summary>
public sealed class StreamTracker
{
    private readonly Lock _gate = new();
    private HookEvent? _last;
    private HookEvent? _sessionStart;

    /// <summary>The event that opened the current app session (start), or null when no app is running.</summary>
    public HookEvent? Session { get { lock (_gate) return _sessionStart; } }

    /// <summary>True while a client is connected (after start/resume, before pause/stop).</summary>
    public bool Active { get { lock (_gate) return _last?.MeansStreamActive == true; } }

    public HookEvent? Last { get { lock (_gate) return _last; } }

    public void Apply(HookEvent e)
    {
        lock (_gate)
        {
            _last = e;
            if (e.Kind == HookKind.Start) _sessionStart = e;
            else if (e.Kind == HookKind.Stop) _sessionStart = null;
        }
    }

    /// <summary>
    /// Called when the stream host process isn't running: an undo hook can't have fired,
    /// so drop any stale "active" flag instead of reporting Streaming forever.
    /// </summary>
    public bool ClearIfActive()
    {
        lock (_gate)
        {
            if (_last is null && _sessionStart is null) return false;
            _last = null;
            _sessionStart = null;
            return true;
        }
    }
}
