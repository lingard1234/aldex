using System.ComponentModel;
using System.Globalization;

namespace Aldex.Mmi.Core;

/// <summary>
/// The one screen of the skeleton: PM1 state and its buttons. W6 replaces it with the v6 screens.
/// No Avalonia types here, so it is tested without a window.
/// </summary>
public sealed class MainViewModel : INotifyPropertyChanged
{
    private const string NoValue = "--";

    private readonly ICtcClient _ctc;

    /// <param name="ctc">Source of state and target of commands.</param>
    /// <param name="post">Runs an action on the UI thread.</param>
    public MainViewModel(ICtcClient ctc, Action<Action> post)
    {
        _ctc = ctc;
        ctc.StateReceived += (modules, job) => post(() => Show(modules, job));
        ctc.ReplyReceived += reply => post(() =>
            Update(() => LastReply = reply.Accepted ? "ACCEPTED" : $"REJECTED: {reply.Reason}"));
        ctc.Disconnected += () => post(() => Update(() =>
        {
            CtcConnected = false;
            Pm1 = null;
            Job = null;
        }));
    }

    public event PropertyChangedEventHandler? PropertyChanged;

    public bool CtcConnected { get; private set; }
    public ModuleStatus? Pm1 { get; private set; }
    public JobStatus? Job { get; private set; }
    public string LastReply { get; private set; } = NoValue;

    /// <summary>UI-01: no operation while the CTC is disconnected.</summary>
    public bool CanOperate => CtcConnected && Pm1 is { Online: true };

    public string LinkText => !CtcConnected ? "CTC DISCONNECTED" : CanOperate ? "CONNECTED" : "PM1 OFFLINE";
    public string StateText => Pm1?.State ?? NoValue;
    public string HeaterText => Format(Pm1?.HeaterC, "F1", "°C");
    public string PressureText => Format(Pm1?.ChamberTorr, "F3", "Torr");

    public string JobText => Job is { } j ? $"{j.Id} {j.State} {j.Done}/{j.Total}" : NoValue;

    public Task SendAsync(string command) => SendToAsync("PM1", command);

    /// <summary>e.g. "START" for every wafer, "START 1-3" for some, "ABORT".</summary>
    public Task SendJobAsync(string command) => SendToAsync("JOB", command);

    /// <summary>Robots and load locks by hand, e.g. "MOVE LP1 LLA". Refused while a job runs.</summary>
    public Task SendTmcAsync(string command) => SendToAsync("TMC", command);

    private async Task SendToAsync(string module, string command)
    {
        // The accepted / rejected text arrives through ReplyReceived.
        if (await _ctc.SendAsync(module, command) is null) Update(() => LastReply = "NOT SENT: CTC DISCONNECTED");
    }

    private void Show(IReadOnlyList<ModuleStatus> modules, JobStatus? job) => Update(() =>
    {
        CtcConnected = true;
        Pm1 = modules.FirstOrDefault(m => m.Id == "PM1");
        Job = job;
    });

    // One screen with a handful of values: refresh all bindings instead of tracking each one.
    private void Update(Action change)
    {
        change();
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(string.Empty));
    }

    private static string Format(double? value, string format, string unit) =>
        value is { } v ? $"{v.ToString(format, CultureInfo.InvariantCulture)} {unit}" : NoValue;
}
