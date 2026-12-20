namespace HostAgent.Core.Config;

/// <summary>
/// Where config and data live. The "home" folder is the repo root (the folder holding config/hostagent.yaml):
///   1. HOSTAGENT_HOME environment variable, if set;
///   2. otherwise walk up from the executable's folder until config/hostagent.yaml is found
///      (works for bin/Debug builds and for a published copy placed inside the repo);
///   3. otherwise %ProgramData%\HostAgent.
/// </summary>
public sealed record AgentPaths(string Home)
{
    public string ConfigFile => Path.Combine(Home, "config", "hostagent.yaml");
    public string DataDir => Path.Combine(Home, "data");
    public string Database => Path.Combine(DataDir, "hostagent.db");
    public string LogDir => Path.Combine(DataDir, "logs");

    public static AgentPaths Resolve(string? startDir = null)
    {
        var env = Environment.GetEnvironmentVariable("HOSTAGENT_HOME");
        if (!string.IsNullOrWhiteSpace(env))
            return new AgentPaths(Path.GetFullPath(env));

        var dir = new DirectoryInfo(startDir ?? AppContext.BaseDirectory);
        while (dir is not null)
        {
            if (File.Exists(Path.Combine(dir.FullName, "config", "hostagent.yaml")))
                return new AgentPaths(dir.FullName);
            dir = dir.Parent;
        }

        return new AgentPaths(Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData), "HostAgent"));
    }
}
