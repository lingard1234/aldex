// CTC process. Usage: Aldex.Ctc [config file]
// Runs the jobs, passes commands and state between the MMI and the module, and collects the alarms.
// W5 adds soft interlocks.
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
void Log(string line) => Console.WriteLine($"CTC: t={running.Elapsed.TotalSeconds:F1}s {line}");
var jobs = new JobService(
    new AutoTransfer(alarms, config.Module.Recipe, config.Ctc.RunMinHeaterC, Log), module, () => running.Elapsed, Log);
var mmi = new MmiServer(config.Ctc.MmiPort, TimeSpan.FromMilliseconds(config.Ctc.MmiStatePeriodMs), module, alarms, jobs);
mmi.Start();
Console.WriteLine($"CTC: MMI port {mmi.Port}");
try
{
    // None of them ends on its own, so the first to finish carries the error or the stop.
    await await Task.WhenAny(module.RunAsync(stop.Token), mmi.RunAsync(stop.Token), jobs.RunAsync(stop.Token));
}
catch (OperationCanceledException)
{
    // Ctrl+C
}
