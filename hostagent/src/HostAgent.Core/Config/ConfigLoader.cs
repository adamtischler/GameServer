using YamlDotNet.Serialization;
using YamlDotNet.Serialization.NamingConventions;

namespace HostAgent.Core.Config;

public static class ConfigLoader
{
    private static readonly IDeserializer Yaml = new DeserializerBuilder()
        .WithNamingConvention(CamelCaseNamingConvention.Instance)
        .IgnoreUnmatchedProperties()
        .Build();

    /// <summary>Parse YAML text. Empty text gives the defaults. Throws on malformed YAML.</summary>
    public static AgentConfig Parse(string yaml)
    {
        if (string.IsNullOrWhiteSpace(yaml))
            return new AgentConfig().Normalize();
        var config = Yaml.Deserialize<AgentConfig>(yaml) ?? new AgentConfig();
        return config.Normalize();
    }

    /// <summary>Load from disk. A missing file gives the defaults.</summary>
    public static AgentConfig Load(string path) =>
        File.Exists(path) ? Parse(File.ReadAllText(path)) : new AgentConfig().Normalize();
}
