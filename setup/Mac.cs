// The Mac as the setup sees and changes it. All changes go through the project's own scripts.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Management;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.Principal;
using System.Text;
using Microsoft.Win32;

interface IMac
{
    bool Pretend { get; }
    Facts Read(Choices c);
    Choices LoadChoices();
    void SaveChoices(Choices c);
    List<string> Sticks();                      // drive letters of USB volumes, with what they are
    void FixSettings(Choices c);
    void PutLoader(string screen, Choices c);
    void Arm();
    void SawScreen(Facts f);
    void SetBrightness();
    void Restart();                             // opens the setup again afterwards
    void Finish();
    string Remove(Choices c);                   // what could not be removed, or empty
    string Report(Facts f, Choices c);
    void Open(string address);
}

class RealMac : IMac
{
    const string ResumeTask = "gmux-win setup";
    static readonly string Programs = Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles);
    static readonly string Windows = Environment.GetFolderPath(Environment.SpecialFolder.Windows);
    // Only administrators can change files there; the scripts run with administrator rights.
    public static string Home = Path.Combine(Programs, "gmux-win-setup");    // the test uses another one
    static readonly string TestHome = Path.Combine(Programs, "gmux-win-test");
    static string ChoicesFile { get { return Path.Combine(Home, "choices.txt"); } }
    static readonly string Self = Assembly.GetExecutingAssembly().Location;
    static string Installed { get { return Path.Combine(Home, "gmux-win-setup.exe"); } }

    public bool Pretend { get { return false; } }

    // Puts the scripts and programs that are inside this exe into the folder.
    static void Unpack()
    {
        Assembly me = Assembly.GetExecutingAssembly();
        foreach (string name in me.GetManifestResourceNames())
        {
            if (!name.StartsWith("payload/")) continue;
            string file = Path.Combine(Home, name.Substring(8).Replace('/', '\\'));
            Directory.CreateDirectory(Path.GetDirectoryName(file));
            using (Stream from = me.GetManifestResourceStream(name))
            using (MemoryStream copy = new MemoryStream())
            {
                from.CopyTo(copy);
                byte[] bytes = copy.ToArray();
                if (!File.Exists(file) || Convert.ToBase64String(File.ReadAllBytes(file)) != Convert.ToBase64String(bytes)) File.WriteAllBytes(file, bytes);
            }
        }
        if (!string.Equals(Self, Installed, StringComparison.OrdinalIgnoreCase)) File.Copy(Self, Installed, true);
    }

    static string Run(string program, string arguments, out int code)
    {
        ProcessStartInfo info = new ProcessStartInfo(program, arguments);
        info.UseShellExecute = false;
        info.CreateNoWindow = true;
        info.RedirectStandardOutput = info.RedirectStandardError = true;
        StringBuilder errors = new StringBuilder();
        using (Process p = new Process())
        {
            p.StartInfo = info;
            p.ErrorDataReceived += delegate(object s, DataReceivedEventArgs e) { if (e.Data != null) errors.AppendLine(e.Data); };
            p.Start();
            p.BeginErrorReadLine();
            string text = p.StandardOutput.ReadToEnd();
            p.WaitForExit();
            code = p.ExitCode;
            return text + errors;
        }
    }

    static string System32(string name) { return Path.Combine(Windows, "System32\\" + name); }

    // Runs one of the scripts. Its error message becomes the message of the exception.
    public static string Script(string name, string arguments)
    {
        Unpack();
        int code;
        string command = "try { & '" + Path.Combine(Home, name).Replace("'", "''") + "' " + arguments + " } catch { 'ERROR ' + $_.Exception.Message; exit 1 }";
        string text = Run(System32("WindowsPowerShell\\v1.0\\powershell.exe"),
            "-NoProfile -NonInteractive -ExecutionPolicy Bypass -EncodedCommand " + Convert.ToBase64String(Encoding.Unicode.GetBytes("$ProgressPreference = 'SilentlyContinue'; " + command)), out code);
        int at = text.IndexOf("ERROR ");
        if (at >= 0) throw new Exception(text.Substring(at + 6).Split('\r', '\n')[0]);
        if (code != 0) throw new Exception(name + " failed: " + text.Trim());
        return text;
    }

    static string DriveArgument(Choices c) { return c.Drive == "" ? "" : " -Drive " + c.Drive; }

    static IEnumerable<ManagementBaseObject> Ask(string question, string scope = "root\\cimv2")
    {
        List<ManagementBaseObject> list = new List<ManagementBaseObject>();
        using (ManagementObjectSearcher s = new ManagementObjectSearcher(scope, question))
            foreach (ManagementBaseObject o in s.Get()) list.Add(o);
        return list;
    }

    static int Number(string key, string name)
    {
        object v = Registry.GetValue("HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Control\\" + key, name, 0);
        return v is int ? (int)v : 0;
    }

    public Facts Read(Choices c)
    {
        Facts f = new Facts();
        string user = "";
        foreach (ManagementBaseObject o in Ask("SELECT Model, UserName FROM Win32_ComputerSystem"))
        {
            f.Model = o["Model"] as string ?? "";
            user = o["UserName"] as string ?? "";
        }
        f.AdminIsUser = user == "" || string.Equals(user, WindowsIdentity.GetCurrent().Name, StringComparison.OrdinalIgnoreCase);
        // Environment.OSVersion says 9200 to a program without the right manifest.
        int.TryParse(Registry.GetValue("HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", "CurrentBuildNumber", "") as string, out f.Build);
        f.SecureBoot = Number("SecureBoot\\State", "UEFISecureBootEnabled") == 1;
        f.FastStartup = Number("Session Manager\\Power", "HiberbootEnabled") == 1;
        // The registry value HibernateEnabled can be missing although hibernation is on.
        byte[] power = new byte[256];
        if (GetPwrCapabilities(power) && power[6] != 0 && power[8] != 0) ReadHibernation(out f.HibernateAc, out f.HibernateDc);
        else f.FastStartup = false;

        foreach (ManagementBaseObject o in Ask("SELECT Name, PNPDeviceID, DriverVersion, InfFilename, ConfigManagerErrorCode, CurrentHorizontalResolution FROM Win32_VideoController"))
        {
            string id = o["PNPDeviceID"] as string ?? "";
            string driver = o["DriverVersion"] as string;
            if (string.Equals(o["InfFilename"] as string, "display.inf", StringComparison.OrdinalIgnoreCase)) driver = null;
            if (id.StartsWith("PCI\\VEN_1002")) { f.Amd = o["Name"] as string ?? ""; f.AmdDriver = driver ?? ""; }
            if (!id.StartsWith("PCI\\VEN_8086&DEV_3E9B")) continue;
            f.IntelVisible = true;
            f.IntelDriver = string.IsNullOrEmpty(driver) ? null : driver;
            f.IntelProblem = Convert.ToInt32(o["ConfigManagerErrorCode"] ?? 0);
            f.ScreenOnIntel = Convert.ToInt32(o["CurrentHorizontalResolution"] ?? 0) > 0;
        }
        foreach (ManagementBaseObject o in Ask("SELECT DeviceID FROM Win32_PnPEntity WHERE DeviceID LIKE 'ACPI\\\\PNP0C14\\\\GMUX%'")) f.Table = true;

        f.Watch = File.Exists(Path.Combine(Programs, "gmux-win\\panelwatch.exe")) && File.Exists(System32("Tasks\\gmux-win panelwatch"));
        f.Armed = File.Exists(System32("Tasks\\gmux-win-intel-test"));
        f.Tried = !f.Armed && Result() != null;

        if (f.Model == Guide.Model && c.Accepted)
        {
            try
            {
                string text = Script("intelpart.ps1", "status" + DriveArgument(c));
                f.Loader = text.Substring(text.IndexOf("Loader: ") + 8).Split('\r', '\n')[0].Trim();
            }
            catch (Exception e) { f.PlaceError = e.Message; }
        }
        return f;
    }

    // What the safety restart wrote down at the last start on Intel.
    static string Result()
    {
        if (!Directory.Exists(TestHome)) return null;
        string[] files = Directory.GetFiles(TestHome, "result-*.txt");
        if (files.Length == 0) return null;
        Array.Sort(files);
        using (FileStream s = new FileStream(files[files.Length - 1], FileMode.Open, FileAccess.Read, FileShare.ReadWrite))
        using (StreamReader r = new StreamReader(s)) return r.ReadToEnd();
    }

    [DllImport("powrprof.dll")] static extern uint PowerGetActiveScheme(IntPtr root, out IntPtr scheme);
    [DllImport("powrprof.dll")] static extern uint PowerReadACValueIndex(IntPtr root, IntPtr scheme, ref Guid group, ref Guid setting, out uint value);
    [DllImport("powrprof.dll")] static extern uint PowerReadDCValueIndex(IntPtr root, IntPtr scheme, ref Guid group, ref Guid setting, out uint value);
    [DllImport("powrprof.dll")] [return: MarshalAs(UnmanagedType.U1)] static extern bool GetPwrCapabilities(byte[] capabilities);
    [DllImport("kernel32.dll")] static extern IntPtr LocalFree(IntPtr memory);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] static extern bool MoveFileEx(string from, string to, int flags);

    static void ReadHibernation(out int ac, out int dc)
    {
        Guid sleep = new Guid("238c9fa8-0aad-41ed-83f4-97be242c8f20"), hibernate = new Guid("9d7815a6-7ee4-497e-8888-515a05f02364");
        IntPtr scheme;
        uint a = 0, d = 0;
        if (PowerGetActiveScheme(IntPtr.Zero, out scheme) == 0)
        {
            PowerReadACValueIndex(IntPtr.Zero, scheme, ref sleep, ref hibernate, out a);
            PowerReadDCValueIndex(IntPtr.Zero, scheme, ref sleep, ref hibernate, out d);
            LocalFree(scheme);
        }
        ac = (int)((a + 59) / 60);
        dc = (int)((d + 59) / 60);
    }

    static void Settings(bool fastStartup, int ac, int dc)
    {
        Registry.SetValue("HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Power", "HiberbootEnabled", fastStartup ? 1 : 0, RegistryValueKind.DWord);
        foreach (string change in new string[] { "hibernate-timeout-ac " + ac, "hibernate-timeout-dc " + dc })
        {
            int code;
            string text = Run(System32("powercfg.exe"), "/change " + change, out code);
            if (code != 0) throw new Exception("powercfg failed: " + text.Trim());
        }
    }

    public void FixSettings(Choices c)
    {
        Facts f = Read(new Choices());
        if (!c.SettingsSaved)
        {
            c.OldFastStartup = f.FastStartup;
            c.OldAc = f.HibernateAc;
            c.OldDc = f.HibernateDc;
            c.SettingsSaved = true;
            SaveChoices(c);         // first, so that the old values cannot get lost
        }
        Settings(false, 0, 0);
    }

    public Choices LoadChoices()
    {
        return ChoicesText.Read(File.Exists(ChoicesFile) ? File.ReadAllLines(ChoicesFile) : new string[0]);
    }

    public void SaveChoices(Choices c)
    {
        Directory.CreateDirectory(Home);
        File.WriteAllLines(ChoicesFile, ChoicesText.Write(c));
    }

    public List<string> Sticks()
    {
        List<string> list = new List<string>();
        foreach (ManagementBaseObject disk in Ask("SELECT Number FROM MSFT_Disk WHERE BusType = 7", "root\\Microsoft\\Windows\\Storage"))
            foreach (ManagementBaseObject part in Ask("SELECT DriveLetter FROM MSFT_Partition WHERE DiskNumber = " + disk["Number"], "root\\Microsoft\\Windows\\Storage"))
            {
                char letter = Convert.ToChar(part["DriveLetter"] ?? '\0');
                if (letter < 'D' || letter > 'Z') continue;
                DriveInfo drive = new DriveInfo(letter.ToString());
                string what = drive.IsReady ? drive.VolumeLabel + ", " + drive.DriveFormat + ", " + drive.TotalSize / 1000000000 + " GB" : "not readable";
                list.Add(letter + ": " + what);
            }
        return list;
    }

    public void PutLoader(string screen, Choices c) { Script("intelpart.ps1", "on -Screen " + screen + DriveArgument(c)); }
    public void Arm() { Script("inteltest.ps1", "arm -Seconds 300 -NoBootLog"); }

    public void SawScreen(Facts f)
    {
        int code;
        Run(System32("shutdown.exe"), "/a", out code);      // fails if no restart waits; that is fine
        if (f.Armed) Script("inteltest.ps1", "disarm");
    }

    public void SetBrightness() { Script("panelsetup.ps1", "on -User '" + WindowsIdentity.GetCurrent().Name.Replace("'", "''") + "'"); }

    public void Restart()
    {
        Unpack();
        string xml = Path.Combine(Home, "resume.xml");
        File.WriteAllText(xml, ResumeXml(), Encoding.Unicode);
        int code;
        string text = Run(System32("schtasks.exe"), "/create /f /tn \"" + ResumeTask + "\" /xml \"" + xml + "\"", out code);
        if (code != 0) throw new Exception("The setup could not arrange to open again: " + text.Trim());
        text = Run(System32("shutdown.exe"), "/r /t 3", out code);
        if (code != 0) throw new Exception("Windows did not accept the restart: " + text.Trim());
    }

    // By file, because only that way the task also starts on battery.
    public static string ResumeXml()
    {
        string user = System.Security.SecurityElement.Escape(WindowsIdentity.GetCurrent().Name);
        return "<?xml version=\"1.0\" encoding=\"UTF-16\"?>\r\n<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">" +
            "<RegistrationInfo><Description>Opens the gmux-win setup once after a restart.</Description></RegistrationInfo>" +
            "<Triggers><LogonTrigger><UserId>" + user + "</UserId></LogonTrigger></Triggers>" +
            "<Principals><Principal id=\"Author\"><UserId>" + user + "</UserId><LogonType>InteractiveToken</LogonType><RunLevel>HighestAvailable</RunLevel></Principal></Principals>" +
            "<Settings><DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries><StopIfGoingOnBatteries>false</StopIfGoingOnBatteries><ExecutionTimeLimit>PT0S</ExecutionTimeLimit></Settings>" +
            "<Actions Context=\"Author\"><Exec><Command>\"" + System.Security.SecurityElement.Escape(Installed) + "\"</Command></Exec></Actions></Task>";
    }

    // The task is needed for one start only.
    public static void Opened()
    {
        int code;
        if (File.Exists(System32("Tasks\\" + ResumeTask))) Run(System32("schtasks.exe"), "/delete /f /tn \"" + ResumeTask + "\"", out code);
    }

    public void Finish()
    {
        string result = Result();
        if (result != null && result.TrimEnd().EndsWith("--- complete")) Script("inteltest.ps1", "disarm");
    }

    public string Remove(Choices c)
    {
        List<string> problems = new List<string>();
        Action<string, Action> step = delegate(string what, Action work)
        {
            try { work(); } catch (Exception e) { problems.Add(what + ": " + e.Message); }
        };
        step("Loader", delegate { Script("intelpart.ps1", "off" + DriveArgument(c)); });
        step("Brightness program", delegate { Script("panelsetup.ps1", "off"); });
        step("Safety restart", delegate { Script("inteltest.ps1", "disarm"); });
        if (c.SettingsSaved) step("Windows settings", delegate { Settings(c.OldFastStartup, c.OldAc, c.OldDc); });
        // What is needed to try again stays if something went wrong.
        if (problems.Count == 0) step("Setup files", delegate
        {
            foreach (string name in new string[] { "intelpart.ps1", "panelsetup.ps1", "inteltest.ps1", "resume.xml", "choices.txt" }) File.Delete(Path.Combine(Home, name));
            if (Directory.Exists(Path.Combine(Home, "out"))) Directory.Delete(Path.Combine(Home, "out"), true);
            if (string.Equals(Self, Installed, StringComparison.OrdinalIgnoreCase))
            {
                MoveFileEx(Installed, null, 4);         // at the next restart; it is running now
                MoveFileEx(Home, null, 4);
            }
            else
            {
                File.Delete(Installed);
                if (Directory.GetFileSystemEntries(Home).Length == 0) Directory.Delete(Home);
            }
        });
        return string.Join("\n", problems.ToArray());
    }

    public string Report(Facts f, Choices c)
    {
        StringBuilder text = new StringBuilder(ReportText.Summary(f, c));
        int code;
        try
        {
            Unpack();
            text.AppendLine("\r\npanel.exe status:\r\n" + Run(Path.Combine(Home, "out\\panel.exe"), "status", out code).Trim());
            text.AppendLine("\r\ngpuinfo.exe:\r\n" + Run(Path.Combine(Home, "out\\gpuinfo.exe"), "", out code).Trim());
        }
        catch (Exception e) { text.AppendLine("not complete: " + e.Message); }
        if (Result() != null) text.AppendLine("\r\nLast test start:\r\n" + Result().Trim());
        // Neither belongs in a public report.
        return ReportText.Hide(ReportText.Hide(text.ToString(), Environment.UserName), Environment.MachineName);
    }

    // Through Explorer, so that the browser does not get administrator rights.
    public void Open(string address) { Process.Start(Path.Combine(Windows, "explorer.exe"), "\"" + address + "\""); }
}

static class ChoicesText
{
    public static string[] Write(Choices c)
    {
        List<string> lines = new List<string>();
        foreach (FieldInfo field in typeof(Choices).GetFields()) lines.Add(field.Name + "=" + field.GetValue(c));
        return lines.ToArray();
    }

    public static Choices Read(string[] lines)
    {
        Choices c = new Choices();
        foreach (string line in lines)
        {
            int at = line.IndexOf('=');
            FieldInfo field = at < 1 ? null : typeof(Choices).GetField(line.Substring(0, at));
            if (field == null) continue;
            string value = line.Substring(at + 1);
            int number;
            if (field.FieldType == typeof(bool)) field.SetValue(c, value == "True");
            else if (field.FieldType == typeof(int)) field.SetValue(c, int.TryParse(value, out number) && number >= 0 ? number : 0);
            else if (field.Name == "Theme") c.Theme = value == "dark" || value == "light" ? value : "";
            // The drive becomes part of a command, so nothing but a drive letter gets through.
            else if (value.Length == 1 && value[0] >= 'D' && value[0] <= 'Z') field.SetValue(c, value);
        }
        return c;
    }
}

static class ReportText
{
    public static string Summary(Facts f, Choices c)
    {
        return "gmux-win test report\r\n" +
            "Mac: " + f.Model + ", Windows build " + f.Build + "\r\n" +
            "AMD: " + f.Amd + ", driver " + f.AmdDriver + "\r\n" +
            "Intel: " + (f.IntelVisible ? "visible, driver " + (f.IntelDriver ?? "none") + ", problem " + f.IntelProblem : "not visible") + "\r\n" +
            "Screen on: " + (f.ScreenOnIntel ? "Intel" : "AMD") + ", brightness table: " + (f.Table ? "yes" : "no") + "\r\n" +
            "Loader: " + (f.Loader ?? "not found") + " on " + (c.Drive == "" ? "the internal partition" : "a USB stick") +
            ", seen working: " + (c.ScreenOk ? "yes" : "no") + ", brightness program: " + (f.Watch ? "yes" : "no") + "\r\n" +
            "Fast Startup " + (f.FastStartup ? "on" : "off") + ", hibernates after " + f.HibernateAc + " / " + f.HibernateDc + " min (charger / battery)\r\n";
    }

    public static string Hide(string text, string secret)
    {
        return string.IsNullOrEmpty(secret) || secret.Length < 3 ? text :
            System.Text.RegularExpressions.Regex.Replace(text, System.Text.RegularExpressions.Regex.Escape(secret), "(hidden)", System.Text.RegularExpressions.RegexOptions.IgnoreCase);
    }
}
