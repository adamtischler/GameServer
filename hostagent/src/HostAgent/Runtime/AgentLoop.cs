using HostAgent.Core.Hooks;
using HostAgent.Core.State;
using HostAgent.Core.Storage;
using HostAgent.Core.Telemetry;
using HostAgent.Sensors;
using HostAgent.Signals;
using HostAgent.Win32;

namespace HostAgent.Runtime;

/// <summary>
/// The one loop that does all periodic work:
///   every state.checkSeconds      -> read cheap signals, update state, record transitions
///   when the state's interval is due -> read sensors, store a sample with energy
///   every 10 minutes              -> roll up and prune storage
/// Sleeping between ticks with Task.Delay costs nothing; there are no other timers or threads.
/// </summary>
public sealed class AgentLoop(
    ConfigHolder config,
    LiveState live,
    StreamTracker stream,
    Store store,
    GameDetector games,
    LhmSensors sensors,
    ILogger<AgentLoop> log) : BackgroundService
{
    private readonly SelfMetrics _self = new();
    private HostState? _state;
    private DateTimeOffset _stateSince = DateTimeOffset.Now;
    private DateTimeOffset? _lastSampleAt;
    private DateTimeOffset _lastMaintenance = DateTimeOffset.MinValue;
    private Sample? _lastSample;

    protected override async Task ExecuteAsync(CancellationToken stop)
    {
        games.Configure(config.Current.Games);
        config.Changed += c => games.Configure(c.Games);
        // Any session still open belongs to a previous run of the agent.
        store.CloseOpenSessions(DateTimeOffset.UtcNow);

        while (!stop.IsCancellationRequested)
        {
            try
            {
                Tick();
            }
            catch (Exception ex)
            {
                log.LogError(ex, "Agent tick failed");
            }

            try
            {
                await Task.Delay(TimeSpan.FromSeconds(config.Current.State.CheckSeconds), stop);
            }
            catch (OperationCanceledException)
            {
                break;
            }
        }
        sensors.Close();
    }

    private void Tick()
    {
        var cfg = config.Current;
        var now = DateTimeOffset.UtcNow;

        // 1. Cheap signals.
        var hostRunning = GameDetector.IsProcessRunning(cfg.Vibepollo.ProcessName);
        if (!hostRunning && stream.ClearIfActive())
        {
            log.LogInformation("Stream host not running; cleared stale stream state");
            store.CloseOpenSessions(now);
        }

        var inputs = new StateInputs(
            StreamActive: stream.Active,
            RunningGame: games.FindRunningGame(cfg.Games),
            SinceLastInput: Native.SinceLastInput());
        var state = StateRules.Evaluate(inputs, TimeSpan.FromSeconds(cfg.State.IdleAfterSeconds));
        var reason = StateRules.Explain(state, inputs);

        if (state != _state)
        {
            log.LogInformation("State {Old} -> {New} ({Reason})", _state?.ToString() ?? "(start)", state, reason);
            store.AddStateChange(now, state, reason);
            _state = state;
            _stateSince = now;
        }

        // 2. Sensors, if due for this state.
        var interval = cfg.Telemetry.IntervalSeconds.GetValueOrDefault(state, TelemetrySectionDefault(state));
        if (interval > 0 && (_lastSampleAt is null || (now - _lastSampleAt.Value).TotalSeconds >= interval - 0.5))
        {
            var reading = sensors.Read();
            var gap = _lastSampleAt is null ? interval : (now - _lastSampleAt.Value).TotalSeconds;
            var counted = Math.Min(gap, interval * 2.0);
            var sample = new Sample(now, state, reading, _self.Read(), counted,
                EnergyMath.EnergyWh(reading.CpuWatts, reading.GpuWatts, gap, interval));
            store.AddSample(sample);
            _lastSample = sample;
            _lastSampleAt = now;
        }
        else if (interval == 0 && sensors.IsOpen)
        {
            // Sampling paused in this state: release the sensor driver and its memory.
            sensors.Close();
            _lastSampleAt = null;
        }

        live.Set(new LiveState.Snapshot(state, reason, _stateSince, inputs.RunningGame,
            Math.Round(inputs.SinceLastInput.TotalSeconds), hostRunning, _lastSample));

        // 3. Housekeeping.
        if (now - _lastMaintenance > TimeSpan.FromMinutes(10))
        {
            store.RollupAndPrune(now, cfg.Telemetry.RawRetentionHours, cfg.Telemetry.MinuteRetentionDays);
            _lastMaintenance = now;
        }
    }

    private static int TelemetrySectionDefault(HostState s) => Core.Config.TelemetrySection.DefaultInterval(s);
}
