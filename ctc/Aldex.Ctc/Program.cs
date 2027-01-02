// CTC process. Usage: Aldex.Ctc [config file]
// Passes commands and state between the MMI and the module, and collects the alarms.
// W5 adds jobs, the scheduler and soft interlocks.
using System.Diagnostics;
using Aldex.Ctc;
using Aldex.Ctc.Alarms;
using Aldex.Ctc.Mmi;
using Aldex.Ctc.Module;

var configFile = args is [var file, ..] ? file : "config/aldex.yml";
var config = Config.Load(configFile);
var definitions = AlarmDefinitions.Load(Path.Combine(Path.GetDirectoryName(configFile)!, config.Ctc.Alarms));
var running = Stopwatch.StartNew();
var alarms = new AlarmBook(definitions, () => running.Elapsed);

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
    TimeSpan.FromMilliseconds(config.Ctc.ModuleReplyTimeoutMs),
    alarms);
var mmi = new MmiServer(config.Ctc.MmiPort, TimeSpan.FromMilliseconds(config.Ctc.MmiStatePeriodMs), module, alarms);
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
