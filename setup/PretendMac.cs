// A pretend Mac, for the preview and the test. Nothing on the computer is changed.
using System.Collections.Generic;

class PretendMac : IMac
{
    public Facts State = new Facts { Model = Guide.Model, Build = 26200, FastStartup = true, HibernateAc = 240, HibernateDc = 180,
        Amd = "AMD Radeon Pro 5500M", AmdDriver = "32.0.12019.1028", PlaceError = "Found 0 small partitions on the internal disk instead of 1. Nothing was done." };
    public Choices Saved = new Choices();
    public List<string> Stick = new List<string> { "E: MYSTICK, FAT32, 16 GB" };
    public List<string> Log = new List<string>();
    public bool PartitionExists = true, StartsOnIntel = true;
    public string Fail;                         // the next action fails with this

    public bool Pretend { get { return true; } }
    void Did(string what)
    {
        if (Fail != null) { string text = Fail; Fail = null; throw new System.Exception(text); }
        Log.Add(what);
    }
    public Facts Read(Choices c)
    {
        bool found = c.Drive != "" || PartitionExists;
        if (!found) State.Loader = null; else if (State.Loader == null) State.Loader = "none";
        State.PlaceError = found ? "" : "Found 0 small partitions on the internal disk instead of 1. Nothing was done.";
        return State;
    }
    public Choices LoadChoices() { return Saved; }
    public void SaveChoices(Choices c) { Saved = c; }
    public List<string> Sticks() { return Stick; }
    public void FixSettings(Choices c)
    {
        Did("settings");
        c.OldFastStartup = State.FastStartup; c.OldAc = State.HibernateAc; c.OldDc = State.HibernateDc; c.SettingsSaved = true;
        State.FastStartup = false; State.HibernateAc = State.HibernateDc = 0;
    }
    public void PutLoader(string screen, Choices c) { Did("loader " + screen); State.Loader = screen; }
    public void Arm() { Did("arm"); State.Armed = true; State.Tried = false; }
    public void SawScreen(Facts f) { Did("seen"); State.Armed = false; }
    public void SetBrightness() { Did("brightness"); State.Watch = true; }
    public void Restart()
    {
        Did("restart");
        State.IntelVisible = true;              // picked with Option
        State.ScreenOnIntel = State.Table = false;
        if (State.Loader != "intel") return;
        State.Armed = false; State.Tried = true;
        if (StartsOnIntel) State.ScreenOnIntel = State.Table = true;
        else { State.IntelVisible = false; State.IntelDriver = null; }      // it restarted on AMD by itself
    }
    public void InstallDriver() { State.IntelDriver = "31.0.101.2146"; }
    public void Finish() { Did("finish"); }
    public string Remove(Choices c) { Did("remove"); State.Loader = "none"; State.Watch = false; return ""; }
    public string Report(Facts f, Choices c) { return ReportText.Summary(f, c); }
    public void Open(string address) { Did("open " + address); if (address.Contains("intel.com") || address.StartsWith("ms-settings")) InstallDriver(); }
}
