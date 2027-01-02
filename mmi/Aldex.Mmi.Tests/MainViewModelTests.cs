using Aldex.Mmi.Core;
using Xunit;

namespace Aldex.Mmi.Tests;

public class MainViewModelTests
{
    private static readonly ModuleStatus Idle = new("PM1", true, "IDLE", 300.04, 0.02);

    private readonly FakeCtc _ctc = new();
    private readonly MainViewModel _vm;

    public MainViewModelTests() => _vm = new MainViewModel(_ctc, action => action());

    [Fact]
    public void State_IsShownWithUnits()
    {
        _ctc.RaiseState(Idle);
        Assert.Equal("CONNECTED", _vm.LinkText);
        Assert.Equal(("IDLE", "300.0 °C", "0.020 Torr"), (_vm.StateText, _vm.HeaterText, _vm.PressureText));
        Assert.True(_vm.CanOperate);
    }

    [Fact]
    public void Disconnect_DisablesOperationAndClearsValues()
    {
        _ctc.RaiseState(Idle);
        _ctc.RaiseDisconnected();
        Assert.False(_vm.CanOperate);
        Assert.Equal("CTC DISCONNECTED", _vm.LinkText);
        Assert.Equal("--", _vm.HeaterText);
    }

    [Fact]
    public void OfflineModule_DisablesOperation()
    {
        _ctc.RaiseState(new ModuleStatus("PM1", false, null, null, null));
        Assert.False(_vm.CanOperate);
        Assert.Equal("PM1 OFFLINE", _vm.LinkText);
    }

    [Fact]
    public async Task Rejection_ShowsTheReason()
    {
        await _vm.SendAsync("RUN");
        Assert.Equal(("PM1", "RUN"), _ctc.Sent);
        _ctc.RaiseReply(new CommandReply(1, false, "NO_WAFER"));
        Assert.Equal("REJECTED: NO_WAFER", _vm.LastReply);
    }

    [Fact]
    public async Task Job_ShowsItsProgressAndTakesCommands()
    {
        _ctc.RaiseState(Idle);
        Assert.Equal("--", _vm.JobText);
        _ctc.RaiseState(Idle, new JobStatus("PJ1", "Processing", 1, 3));
        Assert.Equal("PJ1 Processing 1/3", _vm.JobText);
        await _vm.SendJobAsync("PAUSE");
        Assert.Equal(("JOB", "PAUSE"), _ctc.Sent);
        _ctc.RaiseDisconnected();
        Assert.Equal("--", _vm.JobText);
    }

    [Fact]
    public async Task TransferCommand_GoesToTheTmc()
    {
        await _vm.SendTmcAsync("MOVE LP1 LLA");
        Assert.Equal(("TMC", "MOVE LP1 LLA"), _ctc.Sent);
    }

    [Fact]
    public async Task CommandWithoutConnection_IsReported()
    {
        _ctc.Connected = false;
        await _vm.SendAsync("RUN");
        Assert.Equal("NOT SENT: CTC DISCONNECTED", _vm.LastReply);
    }

    private sealed class FakeCtc : ICtcClient
    {
        public event Action<IReadOnlyList<ModuleStatus>, JobStatus?>? StateReceived;
        public event Action<CommandReply>? ReplyReceived;
        public event Action? Disconnected;

        public bool Connected { get; set; } = true;
        public (string Module, string Command) Sent { get; private set; }

        public Task<long?> SendAsync(string module, string command)
        {
            Sent = (module, command);
            return Task.FromResult<long?>(Connected ? 1 : null);
        }

        public void RaiseState(ModuleStatus module, JobStatus? job = null) => StateReceived?.Invoke([module], job);
        public void RaiseReply(CommandReply reply) => ReplyReceived?.Invoke(reply);
        public void RaiseDisconnected() => Disconnected?.Invoke();
    }
}
