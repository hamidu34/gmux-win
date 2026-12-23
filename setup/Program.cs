using System;
using System.Reflection;
using System.Runtime.Versioning;
using System.Threading;
using System.Windows;

[assembly: TargetFramework(".NETFramework,Version=v4.8", FrameworkDisplayName = ".NET Framework 4.8")]
[assembly: AssemblyTitle("gmux-win setup")]
[assembly: AssemblyProduct("gmux-win")]
[assembly: AssemblyVersion("0.1.0.0")]

static class Program
{
    [STAThread]
    static void Main()
    {
        bool first;
        using (Mutex one = new Mutex(true, "Local\\gmux-win-setup", out first))
        {
            if (!first) return;
            try
            {
#if PREVIEW
                IMac mac = new PretendMac { PartitionExists = false };
#else
                IMac mac = new RealMac();
                RealMac.Opened();
#endif
                new Application().Run(new SetupWindow(mac, false));
            }
            catch (Exception e) { MessageBox.Show(e.Message, "gmux-win setup", MessageBoxButton.OK, MessageBoxImage.Error); }
        }
    }
}
