using System.Net;
using System.Net.Sockets;
using System.Text;
using Aldex.Mmi.Core;
using Xunit;

namespace Aldex.Mmi.Tests;

/// <summary>The client against a fake CTC that speaks the lines in docs/protocols.md.</summary>
public class CtcClientTests
{
    private const string State =
        """{"type":"state","modules":[{"id":"PM1","online":true,"state":"IDLE","heaterC":300,"chamberTorr":0.02}],"job":{"id":"PJ1","state":"Processing","done":1,"total":3}}""";
    private const string Reply = """{"type":"reply","seq":1,"accepted":false,"reason":"NO_WAFER"}""";

    [Fact]
    public async Task ReadsStateAndReply_SendsCommand_ReportsDisconnect()
    {
        using var stop = new CancellationTokenSource(TimeSpan.FromSeconds(20));
        using var listener = new TcpListener(IPAddress.Loopback, 0);
        listener.Start();
        var client = new CtcClient(((IPEndPoint)listener.LocalEndpoint).Port, TimeSpan.FromMilliseconds(50));
        var state = new TaskCompletionSource<IReadOnlyList<ModuleStatus>>();
        var job = new TaskCompletionSource<JobStatus?>();
        var reply = new TaskCompletionSource<CommandReply>();
        var disconnected = new TaskCompletionSource();
        client.StateReceived += (s, j) =>
        {
            state.TrySetResult(s);
            job.TrySetResult(j);
        };
        client.ReplyReceived += r => reply.TrySetResult(r);
        client.Disconnected += () => disconnected.TrySetResult();
        Assert.Null(await client.SendAsync("PM1", "RUN")); // not connected yet

        var run = client.RunAsync(stop.Token);
        using (var ctc = await listener.AcceptTcpClientAsync(stop.Token))
        {
            await ctc.GetStream().WriteAsync(Encoding.UTF8.GetBytes(State + "\n" + Reply + "\n"), stop.Token);
            Assert.Equal([new ModuleStatus("PM1", true, "IDLE", 300, 0.02)], await state.Task.WaitAsync(stop.Token));
            Assert.Equal(new JobStatus("PJ1", "Processing", 1, 3), await job.Task.WaitAsync(stop.Token));
            Assert.Equal(new CommandReply(1, false, "NO_WAFER"), await reply.Task.WaitAsync(stop.Token));

            Assert.Equal(1, await client.SendAsync("PM1", "RUN"));
            using var reader = new StreamReader(ctc.GetStream());
            Assert.Equal(
                """{"type":"command","seq":1,"module":"PM1","command":"RUN"}""",
                await reader.ReadLineAsync(stop.Token));
        }
        await disconnected.Task.WaitAsync(stop.Token);

        await stop.CancelAsync();
        await Assert.ThrowsAnyAsync<OperationCanceledException>(() => run);
    }
}
