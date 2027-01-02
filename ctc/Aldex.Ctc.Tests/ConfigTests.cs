using YamlDotNet.Core;
using Xunit;

namespace Aldex.Ctc.Tests;

public class ConfigTests
{
    private const string Good = """
        module: {command_port: 1, state_port: 2, recipe: r, io_map: x}
        ctc: {alarms: a.yaml, run_min_heater_c: 295, mmi_port: 3, mmi_state_period_ms: 100, module_retry_ms: 500, module_reply_timeout_ms: 1000}
        """;

    [Fact]
    public void RepositoryConfig_IsValid() =>
        Assert.NotEqual(0, Config.Load(Path.Combine(AppContext.BaseDirectory, "aldex.yml")).Ctc.MmiPort);

    [Theory]
    [InlineData("mmi_port: 3, ", "")]
    [InlineData("alarms: a.yaml, ", "")]
    [InlineData("recipe: r, ", "")]
    [InlineData("run_min_heater_c: 295, ", "")]
    [InlineData("mmi_port: 3", "mmi_port: 0")]
    [InlineData("command_port: 1", "command_port: 0")]
    [InlineData("state_port: 2", "state_port: 0")]
    [InlineData("mmi_port: 3", "mmi_port: 65536")]
    [InlineData("mmi_port: 3", "mmi_port: abc")]
    [InlineData("mmi_state_period_ms: 100", "mmi_state_period_ms: 0")]
    public void BadValue_IsRejected(string from, string to)
    {
        Assert.Equal(3, Config.Parse(Good).Ctc.MmiPort);
        Assert.Throws<YamlException>(() => Config.Parse(Good.Replace(from, to)));
    }
}
