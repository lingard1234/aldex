namespace Aldex.Ctc.Jobs;

/// <summary>JOB-01 states (simplified E87). Hold: mapping failed twice, a person has to look at it.</summary>
public enum CarrierState { NotPresent, Placed, Docked, Mapped, InProcess, Complete, ReadyToUnload, Hold }

public enum SlotState { Empty, Present, DoubleSlot, CrossSlot }

public enum MappingOutcome { Mapped, MapAgain, Hold }

/// <summary>A FOUP on a load port with its slot map (JOB-01).</summary>
public sealed class Carrier(string id)
{
    public const int SlotCount = 25;

    private int _failedMappings;

    public string Id { get; } = id;

    public CarrierState State { get; private set; } = CarrierState.NotPresent;

    /// <summary>Index 0 is slot 1. Empty until mapped.</summary>
    public IReadOnlyList<SlotState> Slots { get; private set; } = [];

    /// <summary>The host has seen the slot map and agreed to go on.</summary>
    public bool Confirmed { get; private set; }

    public void Place() => Change(CarrierState.NotPresent, CarrierState.Placed);

    public void Dock() => Change(CarrierState.Placed, CarrierState.Docked);

    /// <summary>The result of one sensor pass, or null when the sensor failed.</summary>
    public MappingOutcome OnMapping(IReadOnlyList<SlotState>? slots)
    {
        if (State != CarrierState.Docked) throw new InvalidOperationException($"carrier {Id} is {State}, not Docked");
        if (slots is null || slots.Count != SlotCount)
        {
            if (++_failedMappings == 1) return MappingOutcome.MapAgain;
            State = CarrierState.Hold;
            return MappingOutcome.Hold;
        }
        Slots = [.. slots];
        State = CarrierState.Mapped;
        return MappingOutcome.Mapped;
    }

    public void Confirm()
    {
        if (State != CarrierState.Mapped) throw new InvalidOperationException($"carrier {Id} is {State}, not Mapped");
        Confirmed = true;
    }

    public void StartProcess() => Change(CarrierState.Mapped, CarrierState.InProcess);

    public void FinishProcess() => Change(CarrierState.InProcess, CarrierState.Complete);

    /// <summary>After the job, or earlier when no wafer has left the carrier.</summary>
    public void Undock()
    {
        if (State is not (CarrierState.Docked or CarrierState.Mapped or CarrierState.Complete))
        {
            throw new InvalidOperationException($"carrier {Id} is {State} and cannot be undocked");
        }
        State = CarrierState.ReadyToUnload;
    }

    /// <summary>Taken off the load port. A carrier whose wafers are in the equipment cannot leave.</summary>
    public void Remove()
    {
        if (State is not (CarrierState.Placed or CarrierState.ReadyToUnload or CarrierState.Hold))
        {
            throw new InvalidOperationException($"carrier {Id} is {State} and cannot be removed");
        }
        State = CarrierState.NotPresent;
        Slots = [];
        Confirmed = false;
        _failedMappings = 0;
    }

    /// <summary>Carrier and slot. The same from mapping until the wafer is back, wherever it is.</summary>
    public string WaferId(int slot) => $"{Id}-{slot:00}";

    private void Change(CarrierState from, CarrierState to)
    {
        if (State != from) throw new InvalidOperationException($"carrier {Id} is {State}, not {from}");
        State = to;
    }
}
