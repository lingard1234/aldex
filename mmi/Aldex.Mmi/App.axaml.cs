using Aldex.Mmi.Core;
using Avalonia;
using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Markup.Xaml;
using Avalonia.Threading;

namespace Aldex.Mmi;

public sealed class App : Application
{
    public override void Initialize() => AvaloniaXamlLoader.Load(this);

    public override void OnFrameworkInitializationCompleted()
    {
        if (ApplicationLifetime is IClassicDesktopStyleApplicationLifetime desktop)
        {
            var port = desktop.Args is [var text, ..] ? int.Parse(text) : 7201;
            var ctc = new CtcClient(port);
            desktop.MainWindow = new MainWindow
            {
                DataContext = new MainViewModel(ctc, action => Dispatcher.UIThread.Post(action)),
            };
            var stop = new CancellationTokenSource();
            desktop.Exit += (_, _) => stop.Cancel();
            _ = Task.Run(() => ctc.RunAsync(stop.Token));
        }
        base.OnFrameworkInitializationCompleted();
    }
}
