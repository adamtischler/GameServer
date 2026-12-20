using System.Collections;
using System.Diagnostics;
using System.Net.Http.Json;
using System.Security;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using HostAgent.Core.Config;
using HostAgent.Core.Hooks;

// hostctl: command-line companion to the HostAgent background app.
// Every command is a thin call to the agent's loopback HTTP API, except install/uninstall/start.

var paths = AgentPaths.Resolve();
var config = ConfigLoader.Load(paths.ConfigFile);
var baseUrl = config.Http.Listen.TrimEnd('/');
var json = new JsonSerializerOptions(JsonSerializerDefaults.Web)
{
    WriteIndented = true,
    Converters = { new JsonStringEnumConverter() },
    DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
};

var command = args.Length > 0 ? args[0].ToLowerInvariant() : "help";
try
{
    return command switch
    {
        "status" => await Status(),
        "sensors" => await Sensors(),
        "hook" => await Hook(args.Skip(1).ToArray()),
        "gameserver" or "vibepollo" => VibepolloHelp(),
        "start" => Start(),
        "stop" => await StopAgent(),
        "open" => Open(),
        "install" => Install(),
        "uninstall" => Uninstall(),
        _ => Help(),
    };
}
catch (HttpRequestException)
{
    Console.Error.WriteLine($"HostAgent isn't reachable at {baseUrl}. Start it with: hostctl start");
    return 2;
}

// ---------------------------------------------------------------- commands

async Task<int> Status()
{
    using var http = Client(TimeSpan.FromSeconds(5));
    var s = await http.GetFromJsonAsync<JsonElement>("/api/status", json);
    var sample = s.TryGetProperty("sample", out var sm) ? sm : default;
    string W(string name) =>
        sample.ValueKind == JsonValueKind.Object && sample.GetProperty("sensors").TryGetProperty(name, out var v) && v.ValueKind == JsonValueKind.Number
            ? $"{v.GetDouble():0}" : "-";

    Console.WriteLine($"State      {s.GetProperty("state")}  ({s.GetProperty("reason")})");
    Console.WriteLine($"Game       {(s.TryGetProperty("runningGame", out var g) ? g.GetString() : "-")}");
    var stream = s.GetProperty("stream");
    Console.WriteLine($"Stream     {(stream.GetProperty("active").GetBoolean() ? "active" : "none")}" +
        (stream.TryGetProperty("session", out var se) ? $"  client={Str(se, "clientName")} app={Str(se, "appName")}" : ""));
    Console.WriteLine($"Power      CPU {W("cpuWatts")} W   GPU {W("gpuWatts")} W   (load CPU {W("cpuLoad")}%  GPU {W("gpuLoad")}%)");
    if (sample.ValueKind == JsonValueKind.Object)
    {
        var self = sample.GetProperty("self");
        Console.WriteLine($"Agent      {self.GetProperty("cpuPercent").GetDouble():0.00}% CPU  {self.GetProperty("privateMb").GetDouble():0} MB private  " +
            $"admin={s.GetProperty("agent").GetProperty("elevated").GetBoolean()}");
    }
    Console.WriteLine($"Dashboard  {baseUrl}/");
    return 0;
}

async Task<int> Sensors()
{
    using var http = Client(TimeSpan.FromSeconds(20));
    var list = await http.GetFromJsonAsync<JsonElement>("/api/sensors", json);
    foreach (var s in list.EnumerateArray())
    {
        var value = s.TryGetProperty("value", out var v) && v.ValueKind == JsonValueKind.Number ? $"{v.GetDouble():0.##}" : "-";
        Console.WriteLine($"{s.GetProperty("hardware").GetString(),-32} {s.GetProperty("type").GetString(),-12} {s.GetProperty("sensor").GetString(),-28} {value}");
    }
    return 0;
}

// Called by Vibepollo. Must be fast and must never fail: a failing global prep command aborts the stream.
async Task<int> Hook(string[] rest)
{
    var what = rest.Length > 0 ? rest[0] : "";
    if (what.Equals("env", StringComparison.OrdinalIgnoreCase))
    {
        DumpEnvironment();
        return 0;
    }
    if (!HookEvent.TryParseKind(what, out var kind))
    {
        Console.Error.WriteLine("usage: hostctl hook <start|stop|resume|pause|env>");
        return 0;
    }

    var e = HookEvent.FromEnvironment(kind, Environment.GetEnvironmentVariables());
    try
    {
        using var http = Client(TimeSpan.FromMilliseconds(1500));
        using var response = await http.PostAsJsonAsync("/api/hooks", e, json);
        response.EnsureSuccessStatusCode();
    }
    catch (Exception ex)
    {
        // Agent down: keep a record so nothing is silently lost, then succeed anyway.
        AppendLog("hooks-undelivered.log", $"{DateTimeOffset.Now:o} {ex.GetType().Name}: {JsonSerializer.Serialize(e, json).ReplaceLineEndings(" ")}");
    }
    return 0;
}

void DumpEnvironment()
{
    var sb = new StringBuilder($"--- {DateTimeOffset.Now:o}{Environment.NewLine}");
    foreach (DictionaryEntry kv in Environment.GetEnvironmentVariables())
    {
        var key = (string)kv.Key;
        if (key.StartsWith("APOLLO_", StringComparison.OrdinalIgnoreCase) || key.StartsWith("SUNSHINE_", StringComparison.OrdinalIgnoreCase))
            sb.AppendLine($"{key}={kv.Value}");
    }
    AppendLog("hook-env.log", sb.ToString());
}

int VibepolloHelp()
{
    var exe = Environment.ProcessPath ?? "hostctl.exe";
    Console.WriteLine($"""
        Add these in the GameServer web UI (https://localhost:47990), under Configuration:

          Command Preparations (global prep commands)
            Do:   "{exe}" hook start
            Undo: "{exe}" hook stop

          State Commands (global state commands)
            Do:   "{exe}" hook resume
            Undo: "{exe}" hook pause

        Leave "elevated" off. hostctl always exits 0 within ~1.5 s, so it can never block or abort a stream.
        To see exactly which variables GameServer passes, temporarily add a command: "{exe}" hook env
        (writes {Path.Combine(paths.LogDir, "hook-env.log")}).
        """);
    return 0;
}

int Start()
{
    var agent = Path.Combine(AppContext.BaseDirectory, "HostAgent.exe");
    if (!File.Exists(agent))
    {
        Console.Error.WriteLine($"HostAgent.exe not found next to hostctl ({agent}). Build with scripts\\build.ps1.");
        return 1;
    }
    Process.Start(new ProcessStartInfo(agent) { UseShellExecute = true, WorkingDirectory = AppContext.BaseDirectory });
    Console.WriteLine($"Started. Dashboard: {baseUrl}/");
    return 0;
}

async Task<int> StopAgent()
{
    using var http = Client(TimeSpan.FromSeconds(5));
    using var response = await http.PostAsync("/api/shutdown", null);
    Console.WriteLine(response.IsSuccessStatusCode ? "Stopping." : $"Agent answered {(int)response.StatusCode}.");
    return 0;
}

int Open()
{
    Process.Start(new ProcessStartInfo($"{baseUrl}/") { UseShellExecute = true });
    return 0;
}

// Logon task, not a Windows service: the agent must run in your desktop session to see keyboard/mouse idle time,
// and "highest privileges" gives it admin rights for CPU power sensors without a UAC prompt.
int Install()
{
    if (!Environment.IsPrivilegedProcess)
    {
        Console.Error.WriteLine("Run this from an administrator terminal (needed to create a task with highest privileges).");
        return 1;
    }
    var agent = Path.Combine(AppContext.BaseDirectory, "HostAgent.exe");
    if (!File.Exists(agent))
    {
        Console.Error.WriteLine($"HostAgent.exe not found next to hostctl ({agent}). Build with scripts\\build.ps1 first.");
        return 1;
    }
    var user = $"{Environment.UserDomainName}\\{Environment.UserName}";
    var xml = $"""
        <?xml version="1.0" encoding="UTF-16"?>
        <Task version="1.4" xmlns="http://schemas.microsoft.com/windows/2004/02/mit/task">
          <RegistrationInfo><Description>HostAgent: game host status, power telemetry and GameServer hooks.</Description></RegistrationInfo>
          <Triggers><LogonTrigger><Enabled>true</Enabled><UserId>{SecurityElement.Escape(user)}</UserId><Delay>PT20S</Delay></LogonTrigger></Triggers>
          <Principals><Principal id="Author"><UserId>{SecurityElement.Escape(user)}</UserId><LogonType>InteractiveToken</LogonType><RunLevel>HighestAvailable</RunLevel></Principal></Principals>
          <Settings>
            <MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>
            <DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>
            <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>
            <ExecutionTimeLimit>PT0S</ExecutionTimeLimit>
            <Priority>7</Priority>
            <RestartOnFailure><Interval>PT1M</Interval><Count>5</Count></RestartOnFailure>
          </Settings>
          <Actions Context="Author"><Exec><Command>{SecurityElement.Escape(agent)}</Command><WorkingDirectory>{SecurityElement.Escape(AppContext.BaseDirectory)}</WorkingDirectory></Exec></Actions>
        </Task>
        """;
    var file = Path.Combine(Path.GetTempPath(), "hostagent-task.xml");
    File.WriteAllText(file, xml, Encoding.Unicode);
    try
    {
        var code = Run("schtasks.exe", $"/Create /TN \"{Names.Task}\" /XML \"{file}\" /F");
        if (code == 0) Run("schtasks.exe", $"/Run /TN \"{Names.Task}\"");
        Console.WriteLine(code == 0 ? $"Installed and started. Dashboard: {baseUrl}/" : "schtasks failed.");
        return code;
    }
    finally
    {
        File.Delete(file);
    }
}

int Uninstall()
{
    if (!Environment.IsPrivilegedProcess)
    {
        Console.Error.WriteLine("Run this from an administrator terminal.");
        return 1;
    }
    Run("schtasks.exe", $"/End /TN \"{Names.Task}\"");
    return Run("schtasks.exe", $"/Delete /TN \"{Names.Task}\" /F");
}

int Help()
{
    Console.WriteLine("""
        hostctl: control the HostAgent background app

          status                     current state, power, stream, agent footprint
          sensors                    every hardware sensor this PC exposes, with values
          open                       open the dashboard in your browser
          start | stop               start or stop the agent (without the logon task)
          install | uninstall        register/remove the logon task (admin terminal)
          gameserver                 print the hook commands to paste into GameServer (alias: vibepollo)
          hook start|stop|resume|pause   called by GameServer; always exits 0
          hook env                   log the APOLLO_*/SUNSHINE_* variables GameServer passes
        """);
    return 0;
}

// ---------------------------------------------------------------- helpers

HttpClient Client(TimeSpan timeout) => new() { BaseAddress = new Uri(baseUrl), Timeout = timeout };

static string Str(JsonElement e, string name) =>
    e.TryGetProperty(name, out var v) && v.ValueKind == JsonValueKind.String ? v.GetString()! : "-";

void AppendLog(string file, string text)
{
    try
    {
        Directory.CreateDirectory(paths.LogDir);
        File.AppendAllText(Path.Combine(paths.LogDir, file), text + Environment.NewLine);
    }
    catch { /* never fail a hook */ }
}

static int Run(string exe, string arguments)
{
    using var p = Process.Start(new ProcessStartInfo(exe, arguments) { UseShellExecute = false })!;
    p.WaitForExit();
    return p.ExitCode;
}

static class Names
{
    public const string Task = "HostAgent";
}