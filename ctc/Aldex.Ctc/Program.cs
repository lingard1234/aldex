// CTC process. Usage: Aldex.Ctc [module command port] [module state port] [mmi port]
// So far it only passes commands and state between the MMI and the module.
// W5 adds jobs, the scheduler, alarms and soft interlocks.
using Aldex.Ctc.Mmi;
using Aldex.Ctc.Module;

int Port(int index, int fallback) => args.Length > index ? int.Parse(args[index]) : fallback;

using var stop = new CancellationTokenSource();
Console.CancelKeyPress += (_, e) =>
{
    e.Cancel = true;
    stop.Cancel();
};

var module = new ModuleLink(Port(0, 7101), Port(1, 7102));
var mmi = new MmiServer(Port(2, 7201), module);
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
