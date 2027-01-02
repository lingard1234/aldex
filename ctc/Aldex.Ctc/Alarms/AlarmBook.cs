using Aldex.Ctc.Module;

namespace Aldex.Ctc.Alarms;

/// <summary>PMC spec 4. Warnings and infos are only recorded, the others go from Active to Cleared.</summary>
public enum AlarmState { Recorded, Active, Acked, Cleared }

/// <summary>
/// One alarm as the operator sees it. Times are in ms of the clock of whoever raised it: simulation time for
/// a module. RootId is the alarm that started the chain this one belongs to, null for the first.
/// </summary>
public sealed record AlarmEntry(
    int Id, string Code, AlarmDefinition Definition, string Module, AlarmState State, string Text, uint Count,
    long RaisedAtMs, long LastAtMs, long? AckedAtMs = null, long? ClearedAtMs = null,
    string? AckedBy = null, string? ClearedBy = null, int? RootId = null)
{
    public bool IsActive => State is AlarmState.Active or AlarmState.Acked;
}

/// <summary>
/// All alarms of the equipment in one list (ALM-01). A module keeps its own records and decides about ACK and
/// CLEAR; here is a copy of them. The CTC's own alarms live only here. now is the time of the CTC's alarms.
/// Thread-safe.
/// </summary>
public sealed class AlarmBook(AlarmDefinitions definitions, Func<TimeSpan> now)
{
    private const string ClosedByRestart = "MODULE-RESTART";
    private const long ChatterMs = 1000; // ALM-01 [2]
    private const int MaxHistory = 10_000;

    private readonly object _gate = new();
    private readonly List<Slot> _slots = []; // by Entry.Id
    private int _lastId;
    private long _revision;

    /// <summary>An alarm that is not cleared yet. A job must not start or resume (PMC spec 4.2).</summary>
    public bool AnyActive
    {
        get
        {
            lock (_gate) return _slots.Any(s => s.Entry.IsActive);
        }
    }

    /// <summary>What changed after revision, in the order of the changes, and the revision to ask with next time.</summary>
    public (IReadOnlyList<AlarmEntry> Entries, long Revision) ChangedSince(long revision)
    {
        lock (_gate)
        {
            if (revision == _revision) return ([], revision);
            return ([.. _slots.Where(s => s.Revision > revision).OrderBy(s => s.Revision).Select(s => s.Entry)], _revision);
        }
    }

    /// <summary>An alarm of the CTC itself.</summary>
    public void Raise(string code, string text)
    {
        lock (_gate)
        {
            var atMs = NowMs();
            // Active: PMC spec 4.2. A warning is never active, so for it the repetition within 1 s counts.
            var same = _slots.FindLast(s => s.Source is null && s.Entry.Code == code &&
                (s.Entry.IsActive || (s.Entry.State == AlarmState.Recorded && atMs - s.Entry.LastAtMs < ChatterMs)));
            if (same is not null)
            {
                Change(same, same.Entry with { Count = same.Entry.Count + 1, LastAtMs = atMs });
                return;
            }
            var definition = definitions[code];
            var state = definition.Grade >= AlarmGrade.Alarm ? AlarmState.Active : AlarmState.Recorded;
            // A module that is in trouble also stops the scheduler, so the oldest active alarm anywhere.
            var cause = _slots.Find(s => s.Entry.IsActive)?.Entry;
            Add(null, 0, new AlarmEntry(++_lastId, code, definition, "SYSTEM", state, text, 1, atMs, atMs,
                RootId: cause?.RootId ?? cause?.Id));
        }
    }

    /// <summary>A record of a module, new or changed.</summary>
    public void Apply(ModuleAlarm alarm)
    {
        lock (_gate)
        {
            var slot = _slots.Find(s => s.Live && s.Source == alarm.Source && s.SourceId == alarm.Id);
            if (slot is not null && !IsSameRecord(slot.Entry, alarm))
            {
                Drop(slot);
                slot = null;
            }
            var definition = definitions[alarm.Code];
            var entry = new AlarmEntry(slot?.Entry.Id ?? ++_lastId, alarm.Code, definition, alarm.Module, alarm.State,
                alarm.Text, alarm.Count, alarm.RaisedAtMs, alarm.LastAtMs, alarm.AckedAtMs, alarm.ClearedAtMs,
                alarm.AckedBy, alarm.ClearedBy, slot?.Entry.RootId);
            if (slot is null) Add(alarm.Source, alarm.Id, entry);
            else if (slot.Entry != entry) Change(slot, entry);
            if (slot is not null) slot.Seen = true;
            else FindRoots(alarm.Source, alarm.Id);
        }
    }

    /// <summary>A new connection: every module sends all its records again, and the process may be another one.</summary>
    public void BeginSync()
    {
        lock (_gate)
        {
            foreach (var slot in _slots) slot.Seen = false;
        }
    }

    /// <summary>The module has sent everything. What did not come belongs to a process that is gone.</summary>
    public void EndSync(string source)
    {
        lock (_gate)
        {
            foreach (var slot in _slots.Where(s => s.Live && s.Source == source && !s.Seen)) Drop(slot);
        }
    }

    /// <summary>
    /// ACK or CLEAR by the operator. The module that raised the alarm decides and sends the changed record.
    /// </summary>
    public async Task<CommandReply> ExecuteAsync(int id, string command, string user, ModuleLink module, CancellationToken ct)
    {
        string source;
        uint sourceId;
        lock (_gate)
        {
            if (command is not ("ACK" or "CLEAR")) return new CommandReply(false, "UNKNOWN_COMMAND");
            var slot = _slots.Find(s => s.Entry.Id == id);
            if (slot is null) return new CommandReply(false, "UNKNOWN_ALARM");
            if (slot.Source is null) return Execute(slot, command, user);
            if (!slot.Live) return new CommandReply(false, "NOT_ACTIVE");
            // Until the record came again, its number may mean another alarm of a restarted module.
            if (!slot.Seen) return new CommandReply(false, "MODULE_OFFLINE");
            (source, sourceId) = (slot.Source, slot.SourceId);
        }
        return await module.SendAlarmAsync(source, command, sourceId, user, ct);
    }

    // None of the CTC's own alarms has a condition for CLEAR (PMC spec 4.3).
    private CommandReply Execute(Slot slot, string command, string user)
    {
        switch (command, slot.Entry.State)
        {
            case ("ACK", AlarmState.Active):
                Change(slot, slot.Entry with { State = AlarmState.Acked, AckedAtMs = NowMs(), AckedBy = user });
                return new CommandReply(true, "NONE");
            case ("CLEAR", AlarmState.Acked):
                Change(slot, slot.Entry with { State = AlarmState.Cleared, ClearedAtMs = NowMs(), ClearedBy = user });
                return new CommandReply(true, "NONE");
            case ("CLEAR", AlarmState.Active):
                return new CommandReply(false, "NOT_ACKED");
            default:
                return new CommandReply(false, "NOT_ACTIVE");
        }
    }

    // A restarted module counts its numbers from 1 again. A record only ever moves forward.
    private static bool IsSameRecord(AlarmEntry old, ModuleAlarm alarm) =>
        old.Code == alarm.Code && old.RaisedAtMs == alarm.RaisedAtMs && old.State <= alarm.State && old.Count <= alarm.Count;

    // ALM-01 [3]: what was already active in the module when this alarm came is taken for its cause. The
    // module's numbers give the order, because after a new connection the records come in another one.
    private void FindRoots(string source, uint fromId)
    {
        var chain = _slots.Where(s => s.Live && s.Source == source).OrderBy(s => s.SourceId).ToList();
        foreach (var slot in chain.Where(s => s.SourceId >= fromId))
        {
            var cause = chain.Find(s => s.SourceId < slot.SourceId && s.Entry.State != AlarmState.Recorded &&
                (s.Entry.ClearedAtMs is not { } cleared || cleared > slot.Entry.RaisedAtMs))?.Entry;
            var root = cause?.RootId ?? cause?.Id;
            if (slot.Entry.RootId != root) Change(slot, slot.Entry with { RootId = root });
        }
    }

    private void Drop(Slot slot)
    {
        slot.Live = false;
        if (slot.Entry.IsActive) Change(slot, slot.Entry with { State = AlarmState.Cleared, ClearedBy = ClosedByRestart });
    }

    private void Add(string? source, uint sourceId, AlarmEntry entry)
    {
        if (_slots.Count >= MaxHistory && _slots.FindIndex(s => !s.Entry.IsActive) is >= 0 and var oldest) _slots.RemoveAt(oldest);
        _slots.Add(new Slot { Source = source, SourceId = sourceId, Entry = entry, Revision = ++_revision });
    }

    private void Change(Slot slot, AlarmEntry entry)
    {
        slot.Entry = entry;
        slot.Revision = ++_revision;
    }

    private long NowMs() => (long)now().TotalMilliseconds;

    private sealed class Slot
    {
        /// <summary>The module that owns the record, null for the CTC.</summary>
        public required string? Source { get; init; }
        public required uint SourceId { get; init; }
        public required AlarmEntry Entry { get; set; }
        public required long Revision { get; set; }

        /// <summary>The module still has this record.</summary>
        public bool Live { get; set; } = true;

        /// <summary>It came over the present connection.</summary>
        public bool Seen { get; set; } = true;
    }
}
