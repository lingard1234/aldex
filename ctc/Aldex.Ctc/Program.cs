// CTC process. Usage: Aldex.Ctc [config file]
// So far it only passes commands and state between the MMI and the module.
// W5 adds jobs, the scheduler, alarms and soft interlocks.
using Aldex.Ctc;
using Aldex.Ctc.Mmi;
using Aldex.Ctc.Module;

var config = Config.Load(args is [var file, ..] ? file : "config/aldex.yml");

using var stop = new CancellationTokenSource();
Console.CancelKeyPress += (_, e) =>
{
    e.Cancel = true;
    stop.Cancel();
};

var module = new ModuleLink(
    config.Module.CommandPort,
    config.Module.StatePort,
    TimeSpan.FromMilliseconds(config.Ctc.ModuleRetryMs),
    TimeSpan.FromMilliseconds(config.Ctc.ModuleReplyTimeoutMs));
var mmi = new MmiServer(config.Ctc.MmiPort, TimeSpan.FromMilliseconds(config.Ctc.MmiStatePeriodMs), module);
mmi.Start();
Console.WriteLine($"CTC: MMI port {mmi.Port}");
try
{
    // Neither ends on its own, so the first to finish carries the error or the stop.
    await await Task.WhenAny(module.RunAsync(stop.Token), mmi.RunAsync(stop.Token));
}
catch (OperationCanceledException)
{
    // Ctrl+C
}
