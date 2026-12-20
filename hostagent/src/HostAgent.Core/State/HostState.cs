namespace HostAgent.Core.State;

/// <summary>What the PC is doing right now. Drives polling rates and (later) power and update policy.</summary>
public enum HostState
{
    /// <summary>No stream, no game, no local input for a while.</summary>
    Idle,
    /// <summary>Someone is at the desk (recent keyboard/mouse input), no game running.</summary>
    LocalUse,
    /// <summary>A game is running and no stream is active, so you're playing at the desk.</summary>
    LocalGaming,
    /// <summary>A Moonlight client is connected through Vibepollo.</summary>
    Streaming,
}

/// <summary>The cheap signals the state is computed from.</summary>
public sealed record StateInputs(
    bool StreamActive,
    string? RunningGame,
    TimeSpan SinceLastInput);

public static class StateRules
{
    /// <summary>
    /// Priority order: Streaming > LocalGaming > LocalUse > Idle.
    /// Streaming wins because a streamed game is also "a running game", and the client's input
    /// arrives as local input; only the stream flag tells them apart.
    /// </summary>
    public static HostState Evaluate(StateInputs inputs, TimeSpan idleAfter)
    {
        if (inputs.StreamActive) return HostState.Streaming;
        if (!string.IsNullOrEmpty(inputs.RunningGame)) return HostState.LocalGaming;
        if (inputs.SinceLastInput < idleAfter) return HostState.LocalUse;
        return HostState.Idle;
    }

    /// <summary>Short human-readable reason, stored with each state change.</summary>
    public static string Explain(HostState state, StateInputs inputs) => state switch
    {
        HostState.Streaming => "stream active",
        HostState.LocalGaming => $"game running: {inputs.RunningGame}",
        HostState.LocalUse => $"input {inputs.SinceLastInput.TotalSeconds:0}s ago",
        _ => $"no input for {inputs.SinceLastInput.TotalMinutes:0} min",
    };
}
