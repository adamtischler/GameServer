using System.Diagnostics;
using System.Text.Json.Serialization;
using HostAgent.Api;
using HostAgent.Core.Config;
using HostAgent.Core.Hooks;
using HostAgent.Core.Storage;
using HostAgent.Runtime;
using HostAgent.Sensors;
using HostAgent.Signals;
using HostAgent.Win32;

// One agent per machine.
using var singleInstance = new Mutex(initiallyOwned: true, @"Global\HostAgent.Singleton", out var isFirst);
if (!isFirst) return 0;

// Background citizen: below-normal priority + EcoQoS, so games and builds always win.
using (var me = Process.GetCurrentProcess()) me.PriorityClass = ProcessPriorityClass.BelowNormal;
Native.EnableEcoQoS();

var paths = AgentPaths.Resolve();
Directory.CreateDirectory(paths.DataDir);
var startupConfig = ConfigLoader.Load(paths.ConfigFile);

var builder = WebApplication.CreateSlimBuilder(new WebApplicationOptions
{
    Args = args,
    ContentRootPath = AppContext.BaseDirectory,
    WebRootPath = Path.Combine(AppContext.BaseDirectory, "wwwroot"),
});
builder.WebHost.UseUrls(startupConfig.Http.Listen);
builder.Logging.ClearProviders();
builder.Logging.AddProvider(new FileLoggerProvider(paths.LogDir));
builder.Logging.AddFilter("Microsoft", LogLevel.Warning);
builder.Services.ConfigureHttpJsonOptions(o =>
{
    o.SerializerOptions.Converters.Add(new JsonStringEnumConverter());
    o.SerializerOptions.DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull;
});

builder.Services.AddSingleton(paths);
builder.Services.AddSingleton<ConfigHolder>();
builder.Services.AddSingleton<LiveState>();
builder.Services.AddSingleton<StreamTracker>();
builder.Services.AddSingleton(_ => new Store(paths.Database));
builder.Services.AddSingleton<GameDetector>();
builder.Services.AddSingleton<LhmSensors>();
builder.Services.AddHostedService<AgentLoop>();

var app = builder.Build();
app.UseDefaultFiles();
app.UseStaticFiles();
Endpoints.Map(app);

app.Logger.LogInformation("HostAgent starting. Home={Home} Listen={Listen} Elevated={Elevated}",
    paths.Home, startupConfig.Http.Listen, Environment.IsPrivilegedProcess);
await app.RunAsync();
return 0;
