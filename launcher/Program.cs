using System.Runtime.InteropServices;
using DFO115USLauncher.Services;

namespace DFO115USLauncher;

internal static class Program
{
    [DllImport("kernel32.dll")]
    private static extern bool AttachConsole(int dwProcessId);
    private const int ATTACH_PARENT_PROCESS = -1;

    [STAThread]
    private static int Main(string[] args)
    {
        if (args.Length > 0 && string.Equals(args[0], "--self-test", StringComparison.OrdinalIgnoreCase))
        {
            AttachConsole(ATTACH_PARENT_PROCESS);
            var serverRoot = args.Length > 1 ? args[1] : @"D:\DNF project\service\115US服务端";
            return SelfTestRunner.Run(serverRoot);
        }

        if (args.Length > 0 && string.Equals(args[0], "--gui-smoke", StringComparison.OrdinalIgnoreCase))
        {
            AttachConsole(ATTACH_PARENT_PROCESS);
            ApplicationConfiguration.Initialize();
            using var smokeForm = new MainForm(smokeMode: true);
            Application.Run(smokeForm);
            return smokeForm.SmokeExitCode;
        }

        using var mutex = new Mutex(true, "Global\\DFO115US_Launcher_SingleInstance", out bool createdNew);
        if (!createdNew)
        {
            MessageBox.Show("115US 登录器已在运行中（请查看系统托盘）。", "DFO 115US 登录器", MessageBoxButtons.OK, MessageBoxIcon.Information);
            return 0;
        }

        Application.SetUnhandledExceptionMode(UnhandledExceptionMode.CatchException);
        Application.ThreadException += (_, e) => LogCrash("UIThreadException", e.Exception);
        AppDomain.CurrentDomain.UnhandledException += (_, e) => LogCrash("UnhandledException", e.ExceptionObject as Exception);
        TaskScheduler.UnobservedTaskException += (_, e) =>
        {
            LogCrash("UnobservedTaskException", e.Exception);
            e.SetObserved();
        };

        ApplicationConfiguration.Initialize();
        Application.Run(new MainForm());
        return 0;
    }

    private static void LogCrash(string kind, Exception? ex)
    {
        try
        {
            var dir = Path.Combine(AppContext.BaseDirectory, "data");
            Directory.CreateDirectory(dir);
            var logPath = Path.Combine(dir, "crash.log");
            File.AppendAllText(logPath, $"[{DateTime.Now:yyyy-MM-dd HH:mm:ss}] [{kind}] {ex}\r\n\r\n");
        }
        catch { }
    }
}
