namespace Aldex.Mmi.Core;

// JSON lines from the CTC. Layout: docs/protocols.md. Declared again here on purpose: the MMI is a
// separate program and does not reference CTC code.

/// <summary>Values are null while the module is offline.</summary>
public sealed record ModuleStatus(string Id, bool Online, string? State, double? HeaterC, double? ChamberTorr);

/// <summary>The current or last job. Done counts the wafers that are back in the carrier.</summary>
public sealed record JobStatus(string Id, string State, int Done, int Total);

public sealed record CommandReply(long Seq, bool Accepted, string Reason);
