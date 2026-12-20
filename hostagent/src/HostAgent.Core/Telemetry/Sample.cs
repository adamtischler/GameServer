using HostAgent.Core.State;

namespace HostAgent.Core.Telemetry;

/// <summary>Hardware readings at one moment. Null = sensor not available (e.g. CPU power without admin).</summary>
public sealed record SensorReading(
    double? CpuWatts,
    double? GpuWatts,
    double? CpuLoad,
    double? GpuLoad,
    double? CpuTempC,
    double? GpuTempC,
    double? RamUsedMb);

/// <summary>How much the agent itself costs. Shown on the dashboard so the footprint budget is visible.</summary>
public sealed record SelfReading(double CpuPercent, double WorkingSetMb, double PrivateMb);

/// <summary>One stored row: a sensor reading plus context and the energy used since the previous row.</summary>
public sealed record Sample(
    DateTimeOffset At,
    HostState State,
    SensorReading Sensors,
    SelfReading Self,
    double IntervalSeconds,
    double? EnergyWh);

public static class EnergyMath
{
    /// <summary>
    /// Energy (Wh) between two samples = (CPU W + GPU W) x seconds / 3600.
    /// The gap is capped at 2x the expected interval: after sleep/hibernate, or while sampling was paused,
    /// the gap is hours long and the PC wasn't drawing that power the whole time.
    /// Returns null if neither power sensor is available.
    /// </summary>
    public static double? EnergyWh(double? cpuWatts, double? gpuWatts, double gapSeconds, double expectedIntervalSeconds)
    {
        if (cpuWatts is null && gpuWatts is null) return null;
        if (gapSeconds <= 0) return 0;
        var seconds = Math.Min(gapSeconds, Math.Max(1, expectedIntervalSeconds) * 2);
        var watts = (cpuWatts ?? 0) + (gpuWatts ?? 0);
        return watts * seconds / 3600.0;
    }
}
