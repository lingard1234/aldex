using Xunit;

namespace Aldex.Ctc.Tests;

/// <summary>SCH-01 strategies, SCH-02 deadlock prevention.</summary>
public class SchedulerPlanTests
{
    [Fact(Skip = "[W5] the same snapshot gives the same decision")]
    public void Decide_DoesNotChangeTheSnapshot() => throw new NotImplementedException();

    [Fact(Skip = "[W5] and logs a warning")]
    public void Decide_FallsBackToS1WhenAStrategyThrows() => throw new NotImplementedException();

    [Fact(Skip = "[W5] no pick while the next station is full")]
    public void Pick_NeedsAReservedDestination() => throw new NotImplementedException();

    [Fact(Skip = "[W5] at most chambers + load lock slots - 1 wafers inside")]
    public void Load_IsLimitedByWip() => throw new NotImplementedException();

    [Fact(Skip = "[W5] while any PM holds a wafer (TC-11)")]
    public void Load_KeepsOneLoadLockForUnloading() => throw new NotImplementedException();

    [Fact(Skip = "[W5] SCH-DL-01 when modules are healthy")]
    public void Stall_Over30SecondsRaisesDeadlockAlarm() => throw new NotImplementedException();

    [Fact(Skip = "[W5] SCH-WO-01, waiting for the operator")]
    public void Stall_CausedByAnAlarmIsNotADeadlock() => throw new NotImplementedException();

    [Fact(Skip = "[W5] random process times, faults and chamber counts")]
    public void Random_10000ScenariosNeverDeadlock() => throw new NotImplementedException();
}
