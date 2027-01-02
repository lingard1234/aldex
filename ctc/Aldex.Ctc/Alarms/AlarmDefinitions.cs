using YamlDotNet.Core;
using YamlDotNet.Serialization;
using YamlDotNet.Serialization.NamingConventions;

namespace Aldex.Ctc.Alarms;

public enum AlarmGrade { Info, Warning, Alarm, Fault }

/// <summary>What the equipment does by itself. Shown to the operator; the PMC and the scheduler act.</summary>
public enum AlarmAction { Hold, Abort, Disable }

public sealed record AlarmDefinition
{
    public required string Name { get; init; }
    public required AlarmGrade Grade { get; init; }
    public required AlarmAction[] Actions { get; init; }

    /// <summary>What the operator has to do.</summary>
    public required string Guide { get; init; }
}

/// <summary>The alarms of config/alarms.yaml by code (ALM-01 [1]).</summary>
public sealed class AlarmDefinitions
{
    private static readonly AlarmDefinition Unknown = new()
    {
        Name = "Unknown Alarm",
        Grade = AlarmGrade.Fault,
        Actions = [],
        Guide = "This code is not in the alarm definitions. Stop and report it.",
    };

    private readonly Dictionary<string, AlarmDefinition> _byCode;

    private AlarmDefinitions(Dictionary<string, AlarmDefinition> byCode) => _byCode = byCode;

    public AlarmDefinition this[string code] => _byCode.GetValueOrDefault(code, Unknown);

    public static AlarmDefinitions Load(string file) => Parse(File.ReadAllText(file));

    /// <summary>Throws YamlException for a definition that is incomplete, wrong or there twice, and for a file without any.</summary>
    public static AlarmDefinitions Parse(string yaml)
    {
        var byCode = new DeserializerBuilder()
            .WithNamingConvention(UnderscoredNamingConvention.Instance)
            .WithEnforceRequiredMembers()
            .WithDuplicateKeyChecking()
            .Build()
            .Deserialize<Dictionary<string, AlarmDefinition>?>(yaml);
        if (byCode is not { Count: > 0 }) throw new YamlException("no alarm definitions");
        // A key without a value passes as present.
        foreach (var (code, definition) in byCode)
        {
            if (definition is not { Name: not null, Actions: not null, Guide: not null })
                throw new YamlException($"alarm {code} is incomplete");
            // A number is read as an enum value even if there is none for it.
            if (!Enum.IsDefined(definition.Grade) || !definition.Actions.All(Enum.IsDefined))
                throw new YamlException($"alarm {code} has an unknown grade or action");
        }
        return new AlarmDefinitions(byCode);
    }
}
