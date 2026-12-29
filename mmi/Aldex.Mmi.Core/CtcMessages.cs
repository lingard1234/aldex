namespace Aldex.Mmi.Core;

// JSON lines from the CTC. Layout: docs/protocols.md. Declared again here on purpose: the MMI is a
// separate program and does not reference CTC code.

/// <summary>Values are null while the module is offline.</summary>
public sealed record ModuleStatus(string Id, bool Online, string? State, double? HeaterC, double? ChamberTorr);

public sealed record CommandReply(long Seq, bool Accepted, string Reason);
