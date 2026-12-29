using YamlDotNet.Serialization;
using YamlDotNet.Serialization.NamingConventions;

namespace Aldex.Mmi.Core;

/// <summary>
/// The parts of config/aldex.yml the MMI uses. There are no defaults: a missing key stops the start.
/// </summary>
public sealed class Config
{
    public required CtcSection Ctc { get; init; }
    public required MmiSection Mmi { get; init; }

    public sealed class CtcSection
    {
        public required ushort MmiPort { get; init; }
    }

    public sealed class MmiSection
    {
        public required ushort CtcRetryMs { get; init; }
    }

    /// <summary>Throws YamlException for a missing key or an unusable value.</summary>
    public static Config Load(string file) => new DeserializerBuilder()
        .WithNamingConvention(UnderscoredNamingConvention.Instance)
        .WithEnforceRequiredMembers()
        .IgnoreUnmatchedProperties() // sections and keys of the other programs
        .Build()
        .Deserialize<Config>(File.ReadAllText(file));
}
