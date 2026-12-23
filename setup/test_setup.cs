// Goes through the setup with a pretend Mac and saves a picture of every page.
//   test_setup.exe <folder for the pictures>
//   test_setup.exe walks 1 100  random clicks
//   test_setup.exe facts        what the real program would see on this computer; changes nothing
using System;
using System.Collections.Generic;
using System.IO;
using System.Reflection;
using System.Runtime.Versioning;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

[assembly: TargetFramework(".NETFramework,Version=v4.8", FrameworkDisplayName = ".NET Framework 4.8")]

static class Test
{
    static int bad;
    static string folder;

    static void Check(string what, bool fine, string got = "")
    {
        if (!fine) bad++;
        if (!fine || got == null) Console.WriteLine((fine ? "ok   " : "FAIL ") + what + (fine ? "" : ": " + got));
    }
    static void Passed(string what) { Console.WriteLine("ok   " + what); }

    static void Click(ButtonBase b) { b.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent)); }
    static void Tick(SetupWindow w) { foreach (object o in w.Page.Children) { CheckBox c = o as CheckBox; if (c != null) c.IsChecked = true; } }

    // In both themes. A change of the theme must not build the page anew.
    static void Picture(SetupWindow w, string name)
    {
        object first = w.Page.Children[0];
        for (int i = 0; i < 2; i++) { Render(w, name + (w.IsDark ? "-dark" : "-light")); Click(w.Theme); }
        Check(name + ": the page stays when the theme changes", w.Page.Children[0] == first);
    }

    static void Render(SetupWindow w, string name)
    {
        Pump();
        FrameworkElement root = (FrameworkElement)w.Root;
        Size size = new Size(root.ActualWidth, root.ActualHeight);
        Cut(root, name);
        if (w.Scroll.ExtentHeight > w.Scroll.ViewportHeight + 1) Console.WriteLine("     " + name + " scrolls: " + (int)w.Scroll.ExtentHeight + " of " + (int)w.Scroll.ViewportHeight);
        RenderTargetBitmap picture = new RenderTargetBitmap((int)(size.Width * 1.5), (int)(size.Height * 1.5), 144, 144, PixelFormats.Pbgra32);
        picture.Render(root);
        PngBitmapEncoder png = new PngBitmapEncoder();
        png.Frames.Add(BitmapFrame.Create(picture));
        using (FileStream s = File.Create(Path.Combine(folder, name + ".png"))) png.Save(s);
    }

    static SetupWindow Open(PretendMac mac, bool shown = true)
    {
        SetupWindow w = new SetupWindow(mac, true);
        if (!shown) { w.Refresh(); return w; }
        // A real window, but outside of the screen, so that the layout is the real one.
        w.WindowStartupLocation = WindowStartupLocation.Manual;
        w.Left = -20000;
        w.ShowInTaskbar = w.ShowActivated = false;
        w.Show();
        Pump();
        return w;
    }
    static void Pump() { Dispatcher.CurrentDispatcher.Invoke(DispatcherPriority.ApplicationIdle, new Action(delegate { })); }

    // Texts that do not fit into their place.
    static void Cut(DependencyObject o, string name)
    {
        TextBlock t = o as TextBlock;
        if (t != null && t.IsVisible && t.TextWrapping == TextWrapping.NoWrap && t.Text != "")
        {
            TextBlock free = new TextBlock { Text = t.Text, FontFamily = t.FontFamily, FontSize = t.FontSize, FontWeight = t.FontWeight };
            free.Measure(new Size(9999, 9999));
            Check(name + ": the text '" + t.Text + "' fits", t.ActualWidth >= free.DesiredSize.Width - 1 && LayoutInformation.GetLayoutClip(t) == null, (int)t.ActualWidth + " of " + (int)free.DesiredSize.Width);
        }
        for (int i = 0; i < VisualTreeHelper.GetChildrenCount(o); i++) Cut(VisualTreeHelper.GetChild(o, i), name);
    }

    static void At(SetupWindow w, Step step, string words, string picture = null)
    {
        Check("page " + step, w.Now == step && w.Shown.Contains(words), "is at " + w.Now + ", shows: " + w.Shown.Split('\n')[0]);
        if (picture != null) Picture(w, picture);
    }
    static void Press(SetupWindow w, string label)
    {
        Button b = (w.Main.Content as string) == label ? w.Main : w.Other;
        Check("button " + label, (b.Content as string) == label && b.IsEnabled && b.Visibility == Visibility.Visible, "main is " + w.Main.Content + ", other is " + w.Other.Content + ", on: " + b.IsEnabled);
        Click(b);
    }

    // Up to the page with the driver.
    static SetupWindow ToDriver(PretendMac mac, bool pictures)
    {
        SetupWindow w = Open(mac);
        At(w, Step.Welcome, "at my own risk", pictures ? "1-welcome" : null);
        Check("Start needs the tick", !w.Main.IsEnabled);
        Tick(w); Press(w, "Start");
        At(w, Step.Check, "Two settings to change", pictures ? "2-check" : null);
        Press(w, "Turn both off");
        At(w, Step.Security, "No Security", pictures ? "3-security" : null);
        Check("Continue needs the tick", !w.Main.IsEnabled);
        Tick(w); Press(w, "Continue");
        return w;
    }

    static void Partition()
    {
        PretendMac mac = new PretendMac { PartitionExists = false };
        SetupWindow w = ToDriver(mac, true);
        At(w, Step.Place, "Make the partition in macOS", "4-place-none");
        mac.PartitionExists = true; Press(w, "Check again");
        At(w, Step.Place, "found, still empty", "4-place-found"); Press(w, "Copy the loader");
        At(w, Step.FirstStart, "The screen stays on AMD this time", "5-first-start"); Press(w, "Restart now");
        At(w, Step.Driver, "not installed", "6-driver");
        mac.InstallDriver(); Press(w, "Check again");
        At(w, Step.Screen, "Give the screen to Intel", "7-screen"); Press(w, "Prepare and restart");
        At(w, Step.Screen, "Can you read this?", "7-screen-seen");
        Check("no way back while the restart waits", w.GoBack.Visibility == Visibility.Collapsed && !(w.Steps.Children[2] is Button)); Press(w, "Yes, the screen works");
        At(w, Step.Brightness, "another chip drives the backlight", "8-brightness"); Press(w, "Set it up");
        At(w, Step.Done, "Every day", "9-ready");
        string log = string.Join(", ", mac.Log.ToArray());
        Check("order of the work", log == "settings, loader amd, restart, arm, loader intel, restart, seen, brightness", log);
        Press(w, "Copy the report");
        At(w, Step.Done, "on the clipboard");
        Click(w.Remover);
        Check("page remove", w.Shown.Contains("The empty partition GPUINTEL stays"), w.Shown);
        Picture(w, "10-remove");
        Click(w.GoBack); At(w, Step.Done, "Every day");
        LookBack(mac, w);
        Click(w.Remover); Press(w, "Remove");
        At(w, Step.Welcome, "Everything is removed");
        Passed("the whole way with the partition, and removing");
    }

    // From the last page back to the first and forward again. Nothing may be done on the way.
    static void LookBack(PretendMac mac, SetupWindow w)
    {
        string[] words = { "at my own risk", "Everything is fine", "No Security", "partition GPUINTEL on the Mac itself", "The screen stays on AMD this time", "works, version 31.0.101.2146", "you said that you can see it", "Brightness program" };
        int did = mac.Log.Count;
        string before = string.Join("|", ChoicesText.Write(mac.Saved));
        for (int i = 7; i >= 0; i--)
        {
            Click(w.GoBack);
            Check("back to " + (Step)i, w.Here == (Step)i && w.Now == Step.Done && w.Shown.Contains(words[i]) && w.Shown.Contains("looking back"), "is at " + w.Here + ": " + w.Shown);
            Picture(w, "11-back-" + (i + 1));
            foreach (object o in w.Page.Children) if (o is CheckBox) Check("the tick is shown and fixed", ((CheckBox)o).IsChecked == true && !((CheckBox)o).IsEnabled);
        }
        Check("no way back from the first page", w.GoBack.Visibility == Visibility.Collapsed);
        for (int i = 1; i <= 8; i++) { Press(w, "Next"); Check("forward to " + (Step)i, w.Here == (Step)i, w.Here.ToString()); }
        At(w, Step.Done, "Every day");
        Click((Button)w.Steps.Children[3]);
        Check("a finished step opens from the list", w.Here == Step.Place, w.Here.ToString());
        Press(w, "Go to the current step");
        Check("and back to the current one", w.Here == Step.Done, w.Here.ToString());
        Check("looking back changes nothing", mac.Log.Count == did && before.Replace("Theme=light", "").Replace("Theme=dark", "") == string.Join("|", ChoicesText.Write(mac.Saved)).Replace("Theme=light", "").Replace("Theme=dark", ""), "did " + (mac.Log.Count - did));

        // Settings that were kept can still be changed there.
        mac.State.HibernateAc = 240; mac.State.HibernateDc = 180; Click((Button)w.Steps.Children[1]); w.Refresh();
        Check("kept settings", w.Shown.Contains("You kept your settings"), w.Shown);
        Picture(w, "11-back-2-kept");
        foreach (object o in new List<object>(System.Linq.Enumerable.Cast<object>(w.Page.Children))) if (o is Button) Click((Button)o);
        Check("are changed when asked", mac.State.HibernateAc == 0 && w.Here == Step.Check && w.Shown.Contains("Everything is fine"), w.Shown);
        Press(w, "Go to the current step");
        Passed("looking back at every step");
    }

    static double Light(string hex)
    {
        double sum = 0;
        double[] part = { 0.2126, 0.7152, 0.0722 };
        for (int i = 0; i < 3; i++)
        {
            double v = Convert.ToInt32(hex.Substring(1 + 2 * i, 2), 16) / 255.0;
            sum += part[i] * (v <= 0.03928 ? v / 12.92 : Math.Pow((v + 0.055) / 1.055, 2.4));
        }
        return sum;
    }
    static void Colours()
    {
        string[] pairs = { "Ink Back 7", "Ink Side 7", "Soft Back 4.5", "Soft Side 4.5", "Accent Back 4.5", "Accent NoteBack 4.5", "Good Back 4.5", "Good Side 4.5", "Warn Back 4.5", "Warn WarnBack 4.5",
            "Bad Back 4.5", "Bad BadBack 4.5", "MainInk MainBack 4.5", "Ink PlainBack 7", "PlainLine Back 3" };
        foreach (bool dark in new bool[] { false, true })
            foreach (string pair in pairs)
            {
                string[] p = pair.Split(' ');
                double a = Light(SetupWindow.Palette(dark)[p[0]]) + 0.05, b = Light(SetupWindow.Palette(dark)[p[1]]) + 0.05, ratio = Math.Max(a, b) / Math.Min(a, b);
                Check((dark ? "dark: " : "light: ") + p[0] + " on " + p[1], ratio >= double.Parse(p[2], System.Globalization.CultureInfo.InvariantCulture), "contrast " + ratio.ToString("0.0"));
            }
        PretendMac mac = new PretendMac();
        SetupWindow w = Open(mac);
        bool first = w.IsDark;
        Click(w.Theme);
        Check("nothing is saved before the start", w.IsDark != first && !mac.Saved.Accepted);
        foreach (string t in new string[] { "dark", "light" })
        {
            mac = new PretendMac(); mac.Saved.Theme = t;
            Check("the theme is remembered", Open(mac).IsDark == (t == "dark"));
        }
        Check("only the two themes", ChoicesText.Read(new string[] { "Theme=dark" }).Theme == "dark" && ChoicesText.Read(new string[] { "Theme=x" }).Theme == "");
        Passed("colours that can be read, in both themes");
    }

    static void Stick()
    {
        PretendMac mac = new PretendMac { Stick = new List<string>() };
        SetupWindow w = ToDriver(mac, false);
        ((RadioButton)w.Page.Children[2]).IsChecked = true;
        At(w, Step.Place, "No USB stick found");
        mac.Stick.Add("E: MYSTICK, FAT32, 16 GB"); Press(w, "Check again");
        At(w, Step.Place, "It must be FAT32", "4-place-stick");
        mac.Fail = "The stick must be formatted as FAT32; it is 'exFAT'. Nothing was done."; Press(w, "Copy the loader");
        At(w, Step.Place, "it is 'exFAT'", "4-place-error"); Press(w, "Copy the loader");
        At(w, Step.FirstStart, "Leave the stick in");
        Check("the stick is remembered", mac.Saved.Drive == "E", mac.Saved.Drive);
        Passed("the USB stick");
    }

    static void Trouble()
    {
        PretendMac mac = new PretendMac();
        SetupWindow w = ToDriver(mac, false);
        Press(w, "Copy the loader"); Press(w, "Restart now");
        mac.State.IntelDriver = "31.0.101.2146"; mac.State.IntelProblem = 43; Press(w, "Check again");
        At(w, Step.Driver, "problem 43", "6-driver-problem");
        mac.State.IntelProblem = 0; Press(w, "Check again");
        mac.Fail = "Windows Update is waiting for a restart. Restart normally first, then arm again."; Press(w, "Prepare and restart");
        At(w, Step.Screen, "Windows Update is waiting", "7-screen-error");
        Check("no loader for Intel without the safety net", mac.State.Loader == "amd", mac.State.Loader);
        mac.StartsOnIntel = false; Press(w, "Prepare and restart");
        At(w, Step.Screen, "did not stay on Intel", "7-screen-black");
        Check("the driver is remembered on AMD", mac.Saved.DriverOk);
        mac.StartsOnIntel = true; Press(w, "Try again");
        At(w, Step.Screen, "Can you read this?");
        Passed("driver problem, waiting update, black screen, second try");

        mac = new PretendMac(); mac.State.Model = "MacBookPro15,1"; mac.Saved.Accepted = true;
        w = Open(mac); At(w, Step.Check, "cannot be used", "2-check-other-mac");
        Check("another Mac has no way on", (string)w.Main.Content == "Check again" && w.Other.Visibility == Visibility.Collapsed);
        mac = new PretendMac(); mac.State.SecureBoot = true; mac.Saved.Accepted = mac.Saved.Checked = true;
        w = Open(mac); At(w, Step.Security, "Secure Boot is still on", "3-security-on");
        Check("Secure Boot has no way on", (string)w.Main.Content == "Check again");
        mac = new PretendMac(); mac.Saved.Accepted = mac.Saved.Checked = mac.Saved.Security = true; mac.State.Loader = "foreign";
        w = Open(mac); At(w, Step.Place, "does not replace it");
        mac.State.Loader = "intel"; w.Refresh();
        At(w, Step.Place, "another version of the loader");
        mac = new PretendMac(); mac.State.Loader = "intel"; mac.State.Armed = true;
        mac.Saved = new Choices { Accepted = true, Checked = true, Security = true, DriverOk = true };
        w = Open(mac); At(w, Step.Screen, "The Mac started on AMD", "7-screen-not-picked");
        Passed("other Mac, Secure Boot, foreign boot file, loader too early, Option missed");
    }

    // Presses whatever can be pressed, with failures in between.
    static void Random(int seed)
    {
        System.Random dice = new System.Random(seed);
        PretendMac mac = new PretendMac { PartitionExists = dice.Next(2) == 0, StartsOnIntel = dice.Next(3) > 0 };
        SetupWindow w = Open(mac, false);
        int seen = 0;
        bool armed = false, driver = false;
        string loader = null;
        for (int i = 0; i < 60; i++)
        {
            List<Action> can = new List<Action>();
            if (w.Main.IsEnabled && w.Main.IsVisible | w.Main.Visibility == Visibility.Visible) can.Add(delegate { Click(w.Main); });
            if (w.Other.Visibility == Visibility.Visible) can.Add(delegate { Click(w.Other); });
            if (w.GoBack.Visibility == Visibility.Visible) can.Add(delegate { Click(w.GoBack); });
            foreach (object o in w.Steps.Children) if (o is Button) { Button open = (Button)o; can.Add(delegate { Click(open); }); }
            can.Add(delegate { Click(w.Theme); });
            if (w.Remover.Visibility == Visibility.Visible && dice.Next(6) == 0) can.Add(delegate { Click(w.Remover); });
            foreach (object o in w.Page.Children)
            {
                ToggleButton t = o as ToggleButton;
                if (t != null) can.Add(delegate { t.IsChecked = true; });
            }
            can.Add(delegate { mac.PartitionExists = !mac.PartitionExists; w.Refresh(); });
            can.Add(delegate { if (mac.State.IntelVisible) { mac.InstallDriver(); mac.State.IntelProblem = dice.Next(4) == 0 ? 43 : 0; } w.Refresh(); });
            can.Add(delegate { mac.State.ScreenOnIntel = mac.State.Table = mac.State.IntelVisible = false; mac.State.IntelDriver = null; w = Open(mac, false); });      // a normal start
            if (dice.Next(8) == 0) mac.Fail = "pretend failure";
            bool back = w.Here != w.Now;
            int count = mac.Log.Count;
            can[dice.Next(can.Count)]();
            if (back) Check("seed " + seed + ": nothing happens while looking back", mac.Log.Count == count, "something was done");
            Check("seed " + seed + ": never ahead of the current step", w.Here <= w.Now, w.Here + " after " + w.Now);
            driver |= mac.Saved.DriverOk || Guide.DriverWorks(mac.State);
            for (; seen < mac.Log.Count; seen++)
            {
                string did = mac.Log[seen];
                if (did == "arm") armed = true;
                if (did == "seen" || did == "remove") armed = false;
                if (did.StartsWith("loader ")) loader = did.Substring(7);
                if (did == "remove") { loader = null; }
                if (did == "loader intel") Check("seed " + seed + ": loader for Intel only with a driver", driver, "too early");
                if (did == "restart" && loader == "intel" && !mac.Saved.ScreenOk) { Check("seed " + seed + ": restart to Intel only with the safety net", armed, "not armed"); armed = false; }
            }
            Check("seed " + seed + ": a page is always there", w.Shown.Length > 20 && w.Main.Content != null, "empty");
        }
    }

    static void Small()
    {
        Choices c = new Choices { Accepted = true, DriverOk = true, Drive = "E", OldAc = 240, SettingsSaved = true };
        Check("choices survive a restart", string.Join("|", ChoicesText.Write(ChoicesText.Read(ChoicesText.Write(c)))) == string.Join("|", ChoicesText.Write(c)));
        c = ChoicesText.Read(new string[] { "Drive=E; Remove-Item C:", "nonsense", "=", "OldAc=-5", "OldDc=x", "Accepted=yes", "Other=1", "Drive=C" });
        Check("a damaged file does no harm", c.Drive == "" && c.OldAc == 0 && c.OldDc == 0 && !c.Accepted);
        Check("names are hidden", ReportText.Hide("C:\\Users\\JaneDoe\\x janedoe", "JaneDoe") == "C:\\Users\\(hidden)\\x (hidden)");
        Passed("saved choices and hidden names");
    }

    // The parts of the real program that can run here without rights and without changes.
    static void Real()
    {
        RealMac.Home = Path.Combine(folder, "it's a test");      // an apostrophe, on purpose
        string got = "no error";
        try { RealMac.Script("panelsetup.ps1", "on"); } catch (Exception e) { got = e.Message; }
        Check("a script's error reaches the window", got == "Run this as administrator. Nothing was done.", got);
        got = RealMac.Script("panelsetup.ps1", "status");
        Check("a script's text reaches the window", got.Contains("Task: ") && got.Contains("Program: "), got);

        Type type = Type.GetTypeFromProgID("Schedule.Service");
        object service = Activator.CreateInstance(type);
        type.InvokeMember("Connect", BindingFlags.InvokeMethod, null, service, new object[0]);
        object task = type.InvokeMember("NewTask", BindingFlags.InvokeMethod, null, service, new object[] { 0 });
        got = "";
        try { task.GetType().InvokeMember("XmlText", BindingFlags.SetProperty, null, task, new object[] { RealMac.ResumeXml() }); }
        catch (Exception e) { got = (e.InnerException ?? e).Message; }
        Check("Windows accepts the task that opens the setup again", got == "", got);
        Passed("scripts, their errors, and the task after a restart");
    }

    [STAThread]
    static int Main(string[] a)
    {
        if (a.Length == 1 && a[0] == "facts")
        {
            Facts f = new RealMac().Read(new Choices());
            foreach (FieldInfo x in typeof(Facts).GetFields()) Console.WriteLine(x.Name + " = " + (x.GetValue(f) ?? "(none)"));
            Console.WriteLine("sticks: " + string.Join("; ", new RealMac().Sticks().ToArray()));
            return 0;
        }
        if (a.Length == 3 && a[0] == "walks")
        {
            for (int seed = int.Parse(a[1]); seed <= int.Parse(a[2]); seed++) Random(seed);
            Passed("random walks " + a[1] + " to " + a[2] + ", 60 clicks each");
        }
        else
        {
            folder = a[0];
            Directory.CreateDirectory(folder);
            Partition(); Stick(); Trouble(); Small(); Colours(); Real();
        }
        Console.WriteLine(bad == 0 ? "all checks passed" : bad + " checks failed");
        return bad == 0 ? 0 : 1;
    }
}
