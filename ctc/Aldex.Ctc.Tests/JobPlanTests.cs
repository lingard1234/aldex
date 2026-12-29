using Xunit;

namespace Aldex.Ctc.Tests;

/// <summary>JOB-01 carrier mapping, JOB-02 job control.</summary>
public class JobPlanTests
{
    [Fact(Skip = "[W5] only correctly seated wafers are processed")]
    public void Mapping_DoubleAndCrossSlotsAreExcluded() => throw new NotImplementedException();

    [Fact(Skip = "[W5] unique and unchanged until the wafer is back")]
    public void Mapping_WaferIdIsCarrierAndSlot() => throw new NotImplementedException();

    [Fact(Skip = "[W5] second failure puts the carrier on Hold")]
    public void Mapping_SensorErrorIsRetriedOnceThenHolds() => throw new NotImplementedException();

    [Fact(Skip = "[W5] with a reason code")]
    public void Create_UnknownRecipeIsRejected() => throw new NotImplementedException();

    [Fact(Skip = "[W5] with a reason code")]
    public void Create_CarrierInUseIsRejected() => throw new NotImplementedException();

    [Fact(Skip = "[W5] JOB-START-NG (TC-09)")]
    public void Start_IsRejectedWhileAnAlarmIsActive() => throw new NotImplementedException();

    [Fact(Skip = "[W5] waiting wafers are not started")]
    public void Stop_FinishesWafersInProcess() => throw new NotImplementedException();

    [Fact(Skip = "[W5] PARTIAL or NOT PROCESSED by position (TC-08)")]
    public void Abort_ReturnsEveryWaferToItsSlot() => throw new NotImplementedException();
}
