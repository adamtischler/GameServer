using HostAgent.Core.State;
using HostAgent.Core.Telemetry;

namespace HostAgent.Runtime;

/// <summary>Latest values, written by the agent loop and read by the HTTP API. Immutable snapshot swapped atomically.</summary>
public sealed class LiveState
{
    public sealed record Snapshot(
        HostState State,
        string Reason,
        DateTimeOffset Since,
        string? RunningGame,
        double SecondsSinceInput,
        bool StreamHostRunning,
        Sample? LastSample);

    private volatile Snapshot _current = new(HostState.LocalUse, "starting", DateTimeOffset.Now, null, 0, false, null);

    public Snapshot Current => _current;

    public void Set(Snapshot snapshot) => _current = snapshot;

    public DateTimeOffset StartedAt { get; } = DateTimeOffset.Now;
}
