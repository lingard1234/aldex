using Xunit;

namespace Aldex.Ctc.Tests;

/// <summary>ALM-03 soft interlocks, SYS-02 module link.</summary>
public class AlarmPlanTests
{
    [Fact(Skip = "[W5] shown to the operator")]
    public void Interlock_RejectionNamesTheUnmetCondition() => throw new NotImplementedException();

    [Fact(Skip = "[W5] not even in maintenance mode")]
    public void Interlock_SafetyRuleCannotBeBypassed() => throw new NotImplementedException();

    [Fact(Skip = "[W5] the other modules keep running")]
    public void Link_LostModuleGoesOfflineAlone() => throw new NotImplementedException();

    [Fact(Skip = "[W5] 1 s period, then reconnect")]
    public void Link_ThreeMissedHeartbeatsDisconnect() => throw new NotImplementedException();
}
