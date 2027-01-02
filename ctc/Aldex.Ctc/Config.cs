using YamlDotNet.Core;
using YamlDotNet.Serialization;
using YamlDotNet.Serialization.NamingConventions;

namespace Aldex.Ctc;

/// <summary>
/// The parts of config/aldex.yml the CTC uses. There are no defaults: a missing key stops the start.
/// </summary>
public sealed class Config
{
    public required ModuleSection Module { get; init; }
    public required CtcSection Ctc { get; init; }

    public sealed class ModuleSection
    {
        public required string Recipe { get; init; }
        public required ushort CommandPort { get; init; }
        public required ushort StatePort { get; init; }
    }

    public sealed class CtcSection
    {
        /// <summary>Path of the alarm definitions, from the folder of the config file.</summary>
        public required string Alarms { get; init; }
        /// <summary>A job sends no RUN to a chamber that is colder.</summary>
        public required double RunMinHeaterC { get; init; }
        public required ushort MmiPort { get; init; }
        public required ushort MmiStatePeriodMs { get; init; }
        public required ushort ModuleRetryMs { get; init; }
        public required ushort ModuleReplyTimeoutMs { get; init; }
    }

    /// <summary>Throws YamlException for a missing key or an unusable value.</summary>
    public static Config Load(string file) => Parse(File.ReadAllText(file));

    public static Config Parse(string yaml)
    {
        var config = new DeserializerBuilder()
            .WithNamingConvention(UnderscoredNamingConvention.Instance)
            .WithEnforceRequiredMembers()
            .IgnoreUnmatchedProperties() // sections and keys of the other programs
            .Build()
            .Deserialize<Config>(yaml);
        // Port 0 would open a random port that the MMI cannot know.
        if (config.Module.CommandPort == 0 || config.Module.StatePort == 0 || config.Ctc.MmiPort == 0)
        {
            throw new YamlException("a port must not be 0");
        }
        if (config.Ctc.MmiStatePeriodMs == 0) throw new YamlException("ctc.mmi_state_period_ms must not be 0");
        return config;
    }
}
