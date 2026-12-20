using System.Diagnostics;
using HostAgent.Core.Telemetry;

namespace HostAgent.Sensors;

/// <summary>The agent's own CPU and memory use, averaged since the previous call.</summary>
public sealed class SelfMetrics
{
    private readonly Process _self = Process.GetCurrentProcess();
    private TimeSpan _lastCpu;
    private long _lastTicks;

    public SelfMetrics()
    {
        _lastCpu = _self.TotalProcessorTime;
        _lastTicks = Stopwatch.GetTimestamp();
    }

    public SelfReading Read()
    {
        _self.Refresh();
        var cpu = _self.TotalProcessorTime;
        var now = Stopwatch.GetTimestamp();
        var wall = Stopwatch.GetElapsedTime(_lastTicks, now);
        // Percent of the whole machine (all logical cores), the same scale Task Manager uses.
        var percent = wall.TotalMilliseconds > 0
            ? (cpu - _lastCpu).TotalMilliseconds / wall.TotalMilliseconds / Environment.ProcessorCount * 100
            : 0;
        _lastCpu = cpu;
        _lastTicks = now;
        return new SelfReading(
            Math.Round(percent, 3),
            Math.Round(_self.WorkingSet64 / 1048576.0, 1),
            Math.Round(_self.PrivateMemorySize64 / 1048576.0, 1));
    }
}
