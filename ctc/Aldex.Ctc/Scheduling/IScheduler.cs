namespace Aldex.Ctc.Scheduling;

/// <summary>A strategy that picks what to do next. The same snapshot must give the same answer.</summary>
public interface IScheduler
{
    string Name { get; }

    /// <summary>The actions to start now, in order. Empty when it is best to wait.</summary>
    IReadOnlyList<EquipmentAction> Decide(EquipmentSnapshot snapshot);
}
