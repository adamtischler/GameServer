using HostAgent.Core.Telemetry;
using LibreHardwareMonitor.Hardware;

namespace HostAgent.Sensors;

/// <summary>
/// Reads CPU, GPU and memory sensors through LibreHardwareMonitorLib, in-process.
/// Only CPU, GPU and memory are enabled, so each read touches as little hardware as possible.
/// CPU power needs admin rights plus the PawnIO driver; without them CpuWatts is null and everything else still works.
/// LHM isn't thread-safe, so every access goes through one lock.
/// </summary>
public sealed class LhmSensors : IDisposable
{
    private readonly ILogger<LhmSensors> _log;
    private readonly Lock _gate = new();
    private Computer? _computer;

    public LhmSensors(ILogger<LhmSensors> log) => _log = log;

    public bool IsOpen { get { lock (_gate) return _computer is not null; } }

    private Computer Open()
    {
        if (_computer is not null) return _computer;
        var computer = new Computer { IsCpuEnabled = true, IsGpuEnabled = true, IsMemoryEnabled = true };
        computer.Open();
        _computer = computer;
        _log.LogInformation("Sensors opened: {Hardware}",
            string.Join(", ", computer.Hardware.Select(h => $"{h.HardwareType}:{h.Name}")));
        return computer;
    }

    public SensorReading Read()
    {
        lock (_gate)
        {
            try
            {
                var computer = Open();
                double? cpuW = null, gpuW = null, cpuLoad = null, gpuLoad = null, cpuTemp = null, gpuTemp = null, ram = null;

                foreach (var hw in computer.Hardware)
                {
                    UpdateDeep(hw);
                    var sensors = AllSensors(hw).ToList();
                    switch (hw.HardwareType)
                    {
                        case HardwareType.Cpu:
                            cpuW = Sum(cpuW, Pick(sensors, SensorType.Power, "CPU Package", "Package"));
                            cpuLoad ??= Pick(sensors, SensorType.Load, "CPU Total", "Total");
                            cpuTemp ??= Pick(sensors, SensorType.Temperature, "CPU Package", "Core Max", "Core Average", "Tctl/Tdie", "Tdie");
                            break;
                        case HardwareType.GpuNvidia or HardwareType.GpuAmd or HardwareType.GpuIntel:
                            gpuW = Sum(gpuW, Pick(sensors, SensorType.Power, "GPU Package", "GPU Power", "GPU Board Power", "Board", "Package"));
                            gpuLoad = Max(gpuLoad, Pick(sensors, SensorType.Load, "GPU Core", "D3D 3D", "Core"));
                            gpuTemp = Max(gpuTemp, Pick(sensors, SensorType.Temperature, "GPU Core", "GPU Hot Spot", "Core"));
                            break;
                        case HardwareType.Memory when !hw.Name.Contains("Virtual", StringComparison.OrdinalIgnoreCase):
                            // Physical RAM only ("Total Memory"); "Virtual Memory" is commit charge. LHM reports GB.
                            var gb = Pick(sensors, SensorType.Data, "Memory Used", "Used Memory");
                            if (gb is not null) ram = gb * 1024;
                            break;
                    }
                }
                return new SensorReading(cpuW, gpuW, cpuLoad, gpuLoad, cpuTemp, gpuTemp, ram);
            }
            catch (Exception ex)
            {
                _log.LogWarning(ex, "Sensor read failed; will reopen next time");
                Close();
                return new SensorReading(null, null, null, null, null, null, null);
            }
        }
    }

    public sealed record SensorInfo(string Hardware, string HardwareType, string Sensor, string Type, double? Value);

    /// <summary>Every sensor with its current value. Used by `hostctl sensors` to see what this PC exposes.</summary>
    public List<SensorInfo> Dump()
    {
        lock (_gate)
        {
            var computer = Open();
            var list = new List<SensorInfo>();
            foreach (var hw in computer.Hardware)
            {
                UpdateDeep(hw);
                foreach (var s in AllSensors(hw))
                    list.Add(new SensorInfo(s.Hardware.Name, s.Hardware.HardwareType.ToString(), s.Name,
                        s.SensorType.ToString(), s.Value is { } v ? Math.Round(v, 2) : null));
            }
            return list;
        }
    }

    /// <summary>Release the driver and memory, e.g. while sampling is paused for a long time.</summary>
    public void Close()
    {
        lock (_gate)
        {
            try { _computer?.Close(); } catch { /* best effort */ }
            _computer = null;
        }
    }

    private static void UpdateDeep(IHardware hw)
    {
        hw.Update();
        foreach (var sub in hw.SubHardware) UpdateDeep(sub);
    }

    private static IEnumerable<ISensor> AllSensors(IHardware hw) =>
        hw.Sensors.Concat(hw.SubHardware.SelectMany(AllSensors));

    /// <summary>First sensor of the type whose name matches a preferred name (exact, then contains); else the first of that type.</summary>
    private static double? Pick(List<ISensor> sensors, SensorType type, params string[] preferred)
    {
        // A power reading of 0 W means "no access" (CPU power without admin), not a real value, so treat it as missing.
        var ofType = sensors.Where(s => s.SensorType == type && s.Value is not null && !float.IsNaN(s.Value.Value)
                                        && !(type == SensorType.Power && s.Value <= 0)).ToList();
        if (ofType.Count == 0) return null;
        foreach (var name in preferred)
        {
            var exact = ofType.FirstOrDefault(s => s.Name.Equals(name, StringComparison.OrdinalIgnoreCase));
            if (exact is not null) return exact.Value;
        }
        foreach (var name in preferred)
        {
            var partial = ofType.FirstOrDefault(s => s.Name.Contains(name, StringComparison.OrdinalIgnoreCase));
            if (partial is not null) return partial.Value;
        }
        return ofType[0].Value;
    }

    private static double? Sum(double? a, double? b) => a is null ? b : b is null ? a : a + b;
    private static double? Max(double? a, double? b) => a is null ? b : b is null ? a : Math.Max(a.Value, b.Value);

    public void Dispose() => Close();
}
