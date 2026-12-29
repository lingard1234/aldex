using Aldex.Mmi.Core;
using Xunit;

namespace Aldex.Mmi.Tests;

public class ConfigTests
{
    [Fact]
    public void RepositoryConfig_IsValid()
    {
        var config = Config.Load(Path.Combine(AppContext.BaseDirectory, "aldex.yml"));
        Assert.NotEqual(0, config.Ctc.MmiPort);
        Assert.NotEqual(0, config.Mmi.CtcRetryMs);
    }
}
