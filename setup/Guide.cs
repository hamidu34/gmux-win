// What the setup knows about the Mac, and which step comes next. No Windows calls in here, so
// that the test can try every situation.
using System.Collections.Generic;

enum Step { Welcome, Check, Security, Place, FirstStart, Driver, Screen, Brightness, Done }

// Read afresh from Windows each time.
class Facts
{
    public string Model = "";
    public int Build;
    public bool AdminIsUser = true;     // the signed-in user is the administrator who runs this
    public bool SecureBoot;
    public bool FastStartup;
    public int HibernateAc, HibernateDc;    // minutes of sleep, 0: never
    public string Amd = "", AmdDriver = "";
    public bool IntelVisible;
    public string IntelDriver;          // version; null for none or Windows' basic one
    public int IntelProblem;
    public bool ScreenOnIntel;
    public bool Table;                  // the loader's ACPI table
    public string Loader;               // none, amd, intel, older, foreign; null: no place found
    public string PlaceError = "";
    public bool Watch;                  // panelwatch is set up
    public bool Armed;                  // the safety restart waits for the next start on Intel
    public bool Tried;                  // it has run
}

// What only the user can say. Kept over restarts.
class Choices
{
    public bool Accepted, Checked, Security, DriverOk, ScreenOk;
    public string Drive = "";           // letter of the USB stick, or empty for the partition
    public string Theme = "";           // dark, light, or empty: as Windows
    public bool SettingsSaved, OldFastStartup;
    public int OldAc, OldDc;
}

static class Guide
{
    public const string Model = "MacBookPro16,1";
    public static readonly string[] Titles = {
        "Welcome", "Check this Mac", "Allow the loader", "Where to put it", "First start",
        "Intel driver", "Screen on Intel", "Brightness keys", "Ready" };

    // Reasons why this Mac cannot be used. Empty: go on.
    public static List<string> Blockers(Facts f)
    {
        List<string> list = new List<string>();
        if (f.Model != Model) list.Add("This is a " + (f.Model == "" ? "different computer" : f.Model) + ". The loader is made for the screen of the " + Model + " only.");
        if (f.Build < 22000) list.Add("Windows 11 is needed.");
        if (f.SecureBoot) list.Add("Secure Boot is on. The loader is not signed, so the Mac would not start it.");
        if (!f.AdminIsUser) list.Add("Sign in to Windows with an administrator account, and start this program from there.");
        return list;
    }

    public static bool SettingsFine(Facts f) { return !f.FastStartup && f.HibernateAc == 0 && f.HibernateDc == 0; }

    public static bool DriverWorks(Facts f) { return f.IntelVisible && f.IntelDriver != null && f.IntelProblem == 0; }

    // The loader that belongs there now. Without an Intel driver the screen would stay black, so
    // until there is one it must be the loader that leaves the screen on AMD.
    public static string WantedLoader(Facts f, Choices c) { return c.DriverOk || DriverWorks(f) ? "intel" : "amd"; }

    static bool LoaderReady(Facts f, Choices c)
    {
        return f.Loader == "amd" || (f.Loader == "intel" && WantedLoader(f, c) == "intel");
    }

    public static Step Next(Facts f, Choices c)
    {
        if (!c.Accepted) return Step.Welcome;
        bool onlySecureBoot = f.SecureBoot && Blockers(f).Count == 1;
        if (Blockers(f).Count > 0 && !onlySecureBoot) return Step.Check;
        if (!c.Checked) return Step.Check;
        // If the Intel GPU is there, the loader has started once, so the Mac allows it.
        if (onlySecureBoot || (!c.Security && !f.IntelVisible)) return Step.Security;
        if (!LoaderReady(f, c)) return Step.Place;
        if (WantedLoader(f, c) == "amd") return f.IntelVisible ? Step.Driver : Step.FirstStart;
        if (!c.ScreenOk) return Step.Screen;
        return f.Watch ? Step.Done : Step.Brightness;
    }
}
