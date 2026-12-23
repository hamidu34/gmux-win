// The window: the steps on the left, the page of the current step on the right.
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Documents;
using System.Windows.Interop;
using System.Windows.Markup;
using System.Windows.Media;

class SetupWindow : Window
{
    public const string IntelPage = "https://www.intel.com/content/www/us/en/download/776137/intel-7th-10th-gen-processor-graphics-windows.html";
    public static readonly string IssuePage = "https://github.com/hamidu34/gmux-win/issues/new?template=test-report.md";       // empty hides the button

    // Names of the colours. The window looks them up, so a change of the theme needs no new page.
    const string Back = "Back", Side = "Side", Ink = "Ink", Soft = "Soft", Line = "Line", Accent = "Accent", Good = "Good",
        Warn = "Warn", WarnBack = "WarnBack", Bad = "Bad", BadBack = "BadBack", NoteBack = "NoteBack";
    static readonly string[] Names = { Back, Side, Ink, Soft, Line, Accent, Good, Warn, WarnBack, Bad, BadBack, NoteBack,
        "MainBack", "MainInk", "PlainBack", "PlainLine", "Bar" };
    static readonly string[] Light = { "#FFFFFF", "#F4F5F7", "#1B1B1F", "#5C5F66", "#DFE1E6", "#0B61C4", "#1A7F42", "#8A5A00", "#FFF6E0", "#B3261E", "#FDECEA", "#EAF2FC",
        "#0B61C4", "#FFFFFF", "#FFFFFF", "#8B8F98", "#B9BCC4" };
    static readonly string[] Dark = { "#202024", "#18181B", "#F1F1F3", "#ABAFB8", "#38393F", "#7DB8FF", "#62CC8F", "#F2C868", "#3A3017", "#FFA59D", "#46211F", "#1D3149",
        "#1F6FD1", "#FFFFFF", "#2B2C31", "#7A7D87", "#5A5D66" };
    public static Dictionary<string, string> Palette(bool dark)
    {
        Dictionary<string, string> p = new Dictionary<string, string>();
        for (int i = 0; i < Names.Length; i++) p[Names[i]] = (dark ? Dark : Light)[i];
        return p;
    }

    [DllImport("dwmapi.dll")] static extern int DwmSetWindowAttribute(IntPtr window, int attribute, ref int value, int size);
    static bool WindowsIsDark()
    {
        object light = Microsoft.Win32.Registry.GetValue("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", "AppsUseLightTheme", 1);
        return light is int && (int)light == 0;
    }

    public bool IsDark { get; private set; }
    void Colours(bool dark)
    {
        IsDark = dark;
        foreach (KeyValuePair<string, string> c in Palette(dark))
        {
            Brush b = (Brush)new BrushConverter().ConvertFromString(c.Value);
            b.Freeze();
            Resources[c.Key] = b;
        }
        themeIcon.Text = dark ? "\uE706" : "\uE708";       // sun, moon
        themeText.Text = dark ? "Light mode" : "Dark mode";
        IntPtr window = new WindowInteropHelper(this).Handle;
        int on = dark ? 1 : 0;
        if (window != IntPtr.Zero) DwmSetWindowAttribute(window, 20, ref on, 4);        // the title bar
    }
    void SwitchTheme()
    {
        Colours(!IsDark);
        choices.Theme = IsDark ? "dark" : "light";
        // Nothing is written before the user has agreed to start.
        if (choices.Accepted) try { mac.SaveChoices(choices); } catch (Exception) { }
    }

    const string Styles = @"<ResourceDictionary xmlns='http://schemas.microsoft.com/winfx/2006/xaml/presentation' xmlns:x='http://schemas.microsoft.com/winfx/2006/xaml'>
      <Style x:Key='Plain' TargetType='Button'>
        <Setter Property='Background' Value='{DynamicResource PlainBack}'/><Setter Property='Foreground' Value='{DynamicResource Ink}'/><Setter Property='BorderBrush' Value='{DynamicResource PlainLine}'/>
        <Setter Property='Padding' Value='18,8'/><Setter Property='MinWidth' Value='96'/><Setter Property='SnapsToDevicePixels' Value='True'/>
        <Setter Property='Template'><Setter.Value><ControlTemplate TargetType='Button'>
          <Border x:Name='B' Background='{TemplateBinding Background}' BorderBrush='{TemplateBinding BorderBrush}' BorderThickness='1' CornerRadius='5' Padding='{TemplateBinding Padding}'>
            <ContentPresenter HorizontalAlignment='Center' VerticalAlignment='Center' RecognizesAccessKey='True'/></Border>
          <ControlTemplate.Triggers>
            <Trigger Property='IsMouseOver' Value='True'><Setter TargetName='B' Property='Opacity' Value='0.88'/></Trigger>
            <Trigger Property='IsKeyboardFocused' Value='True'><Setter TargetName='B' Property='BorderBrush' Value='{DynamicResource Ink}'/></Trigger>
            <Trigger Property='IsEnabled' Value='False'><Setter TargetName='B' Property='Opacity' Value='0.4'/></Trigger>
          </ControlTemplate.Triggers></ControlTemplate></Setter.Value></Setter>
      </Style>
      <Style x:Key='Main' TargetType='Button' BasedOn='{StaticResource Plain}'>
        <Setter Property='Background' Value='{DynamicResource MainBack}'/><Setter Property='BorderBrush' Value='{DynamicResource MainBack}'/><Setter Property='Foreground' Value='{DynamicResource MainInk}'/></Style>
      <Style x:Key='Quiet' TargetType='Button' BasedOn='{StaticResource Plain}'>
        <Setter Property='Background' Value='Transparent'/><Setter Property='BorderBrush' Value='Transparent'/><Setter Property='Foreground' Value='{DynamicResource Soft}'/>
        <Setter Property='Padding' Value='8,6'/><Setter Property='HorizontalAlignment' Value='Left'/></Style>
      <Style x:Key='Step' TargetType='Button'>
        <Setter Property='HorizontalContentAlignment' Value='Stretch'/><Setter Property='Cursor' Value='Hand'/>
        <Setter Property='Template'><Setter.Value><ControlTemplate TargetType='Button'>
          <Grid Background='Transparent'><Border x:Name='B' Background='{DynamicResource Line}' Opacity='0'/><ContentPresenter/></Grid>
          <ControlTemplate.Triggers>
            <Trigger Property='IsMouseOver' Value='True'><Setter TargetName='B' Property='Opacity' Value='0.6'/></Trigger>
            <Trigger Property='IsKeyboardFocused' Value='True'><Setter TargetName='B' Property='Opacity' Value='0.6'/></Trigger>
          </ControlTemplate.Triggers></ControlTemplate></Setter.Value></Setter>
      </Style>
      <Style TargetType='CheckBox'>
        <Setter Property='Template'><Setter.Value><ControlTemplate TargetType='CheckBox'>
          <DockPanel Background='Transparent'>
            <Border x:Name='B' DockPanel.Dock='Left' Width='18' Height='18' Margin='0,2,10,0' VerticalAlignment='Top' CornerRadius='3' BorderThickness='1.5' BorderBrush='{DynamicResource PlainLine}' Background='{DynamicResource PlainBack}'>
              <Path x:Name='M' Data='M 3,7.5 L 6.2,10.8 L 12,4.2' Stroke='{DynamicResource MainInk}' StrokeThickness='2' Visibility='Hidden'/></Border>
            <ContentPresenter/></DockPanel>
          <ControlTemplate.Triggers>
            <Trigger Property='IsChecked' Value='True'><Setter TargetName='M' Property='Visibility' Value='Visible'/><Setter TargetName='B' Property='Background' Value='{DynamicResource MainBack}'/><Setter TargetName='B' Property='BorderBrush' Value='{DynamicResource MainBack}'/></Trigger>
            <Trigger Property='IsKeyboardFocused' Value='True'><Setter TargetName='B' Property='BorderBrush' Value='{DynamicResource Ink}'/></Trigger>
          </ControlTemplate.Triggers></ControlTemplate></Setter.Value></Setter>
      </Style>
      <Style TargetType='RadioButton'>
        <Setter Property='Template'><Setter.Value><ControlTemplate TargetType='RadioButton'>
          <DockPanel Background='Transparent'>
            <Border x:Name='B' DockPanel.Dock='Left' Width='18' Height='18' Margin='0,2,10,0' VerticalAlignment='Top' CornerRadius='9' BorderThickness='1.5' BorderBrush='{DynamicResource PlainLine}' Background='{DynamicResource PlainBack}'>
              <Ellipse x:Name='M' Width='8' Height='8' Fill='{DynamicResource MainInk}' Visibility='Hidden'/></Border>
            <ContentPresenter/></DockPanel>
          <ControlTemplate.Triggers>
            <Trigger Property='IsChecked' Value='True'><Setter TargetName='M' Property='Visibility' Value='Visible'/><Setter TargetName='B' Property='Background' Value='{DynamicResource MainBack}'/><Setter TargetName='B' Property='BorderBrush' Value='{DynamicResource MainBack}'/></Trigger>
            <Trigger Property='IsKeyboardFocused' Value='True'><Setter TargetName='B' Property='BorderBrush' Value='{DynamicResource Ink}'/></Trigger>
          </ControlTemplate.Triggers></ControlTemplate></Setter.Value></Setter>
      </Style>
      <Style TargetType='ScrollBar'>
        <Setter Property='Width' Value='12'/>
        <Setter Property='Template'><Setter.Value><ControlTemplate TargetType='ScrollBar'>
          <Grid Background='Transparent'><Track x:Name='PART_Track' IsDirectionReversed='True'><Track.Thumb><Thumb><Thumb.Template>
            <ControlTemplate TargetType='Thumb'><Border Margin='3' CornerRadius='3' Background='{DynamicResource Bar}'/></ControlTemplate></Thumb.Template></Thumb></Track.Thumb></Track></Grid>
        </ControlTemplate></Setter.Value></Setter>
      </Style>
    </ResourceDictionary>";

    readonly IMac mac;
    readonly bool atOnce;               // the test does the work without a second thread
    readonly StackPanel steps = new StackPanel(), page = new StackPanel();
    readonly Button main = new Button(), other = new Button(), back = new Button(), theme = new Button(), remove = new Button();
    readonly TextBlock themeIcon = new TextBlock(), themeText = new TextBlock();
    readonly ProgressBar busy = new ProgressBar();
    readonly TextBlock doing = new TextBlock();
    readonly ScrollViewer scroll = new ScrollViewer();
    Action mainWork, otherWork;
    Facts facts = new Facts();
    Choices choices;
    string error, note;
    bool removing, useStick;
    Step? looking;                      // a finished step that the user looks at again
    List<string> sticks = new List<string>();

    public Step Now { get; private set; }
    public Step Here { get { return looking ?? Now; } }
    bool Review { get { return looking.HasValue; } }
    // Not while the Mac is about to restart: then the only thing to do is to click Yes.
    bool MayLook { get { return !removing && !(Now == Step.Screen && facts.ScreenOnIntel); } }
    public UIElement Root { get { return (UIElement)Content; } }
    public ScrollViewer Scroll { get { return scroll; } }
    public StackPanel Page { get { return page; } }
    public Button Main { get { return main; } }
    public Button Other { get { return other; } }
    public Button Theme { get { return theme; } }
    public Button GoBack { get { return back; } }
    public StackPanel Steps { get { return steps; } }
    public Button Remover { get { return remove; } }
    public string Shown { get { return Read(page); } }

    public SetupWindow(IMac mac, bool atOnce)
    {
        this.mac = mac;
        this.atOnce = atOnce;
        choices = mac.LoadChoices();
        Resources = (ResourceDictionary)XamlReader.Parse(Styles);
        Title = mac.Pretend ? "gmux-win setup (preview)" : "gmux-win setup";
        Width = 940; Height = 660; MinWidth = 760; MinHeight = 520;
        WindowStartupLocation = WindowStartupLocation.CenterScreen;
        FontFamily = new FontFamily("Segoe UI Variable Text, Segoe UI");
        FontSize = 14;
        SetResourceReference(BackgroundProperty, Back);
        Content = Layout();
        Colours(choices.Theme == "" ? WindowsIsDark() : choices.Theme == "dark");
        SourceInitialized += delegate { Colours(IsDark); };
        Loaded += delegate { Refresh(); };
    }

    UIElement Layout()
    {
        Grid grid = new Grid();
        grid.SetResourceReference(Panel.BackgroundProperty, Back);
        TextElement.SetFontFamily(grid, FontFamily);
        TextElement.SetFontSize(grid, FontSize);
        grid.SetResourceReference(TextElement.ForegroundProperty, Ink);
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(232) });
        grid.ColumnDefinitions.Add(new ColumnDefinition());

        DockPanel left = new DockPanel { LastChildFill = true };
        left.SetResourceReference(Panel.BackgroundProperty, Side);
        TextBlock name = new TextBlock { Text = "gmux-win", FontSize = 18, FontWeight = FontWeights.SemiBold, Margin = new Thickness(24, 24, 16, 18) };
        DockPanel.SetDock(name, Dock.Top);
        remove.Content = "Remove everything";
        remove.Style = (Style)Resources["Quiet"];
        remove.Margin = new Thickness(16, 0, 16, 2);
        remove.Click += delegate { removing = true; looking = null; error = note = null; Draw(); };
        DockPanel.SetDock(remove, Dock.Bottom);
        StackPanel themeLine = new StackPanel { Orientation = Orientation.Horizontal };
        themeIcon.FontFamily = new FontFamily("Segoe Fluent Icons, Segoe MDL2 Assets");
        themeIcon.VerticalAlignment = VerticalAlignment.Center;
        themeIcon.Margin = new Thickness(0, 0, 8, 0);
        themeLine.Children.Add(themeIcon);
        themeLine.Children.Add(themeText);
        theme.Content = themeLine;
        theme.Style = (Style)Resources["Quiet"];
        theme.Margin = new Thickness(16, 0, 16, 16);
        theme.Click += delegate { SwitchTheme(); };
        DockPanel.SetDock(theme, Dock.Bottom);
        left.Children.Add(name);
        left.Children.Add(theme);
        left.Children.Add(remove);
        left.Children.Add(steps);
        grid.Children.Add(left);

        DockPanel right = new DockPanel();
        Grid.SetColumn(right, 1);
        if (mac.Pretend)
        {
            Border banner = new Border { Padding = new Thickness(32, 8, 32, 8), Child = Text("Preview with a pretend Mac. Nothing on this computer is changed.", Warn) };
            banner.SetResourceReference(Border.BackgroundProperty, WarnBack);
            DockPanel.SetDock(banner, Dock.Top);
            right.Children.Add(banner);
        }
        DockPanel buttons = new DockPanel { LastChildFill = true, Margin = new Thickness(32, 14, 32, 18) };
        main.Style = (Style)Resources["Main"];
        other.Style = (Style)Resources["Plain"];
        other.Margin = new Thickness(0, 0, 10, 0);
        back.Content = "Back";
        back.Style = (Style)Resources["Plain"];
        back.Click += delegate { StepBack(); };
        main.Click += delegate { if (mainWork != null) mainWork(); };
        other.Click += delegate { if (otherWork != null) otherWork(); };
        main.IsDefault = true;
        DockPanel.SetDock(main, Dock.Right);
        DockPanel.SetDock(other, Dock.Right);
        DockPanel.SetDock(back, Dock.Left);
        StackPanel work = new StackPanel { VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(20, 0, 20, 0) };
        busy.IsIndeterminate = true;
        busy.Height = 3;
        busy.BorderThickness = new Thickness(0);
        busy.SetResourceReference(ForegroundProperty, Accent);
        busy.SetResourceReference(BackgroundProperty, Line);
        busy.Visibility = Visibility.Collapsed;
        doing.SetResourceReference(TextBlock.ForegroundProperty, Soft);
        doing.Margin = new Thickness(0, 0, 0, 5);
        work.Children.Add(doing);
        work.Children.Add(busy);
        buttons.Children.Add(main);
        buttons.Children.Add(other);
        buttons.Children.Add(back);
        buttons.Children.Add(work);
        Border bar = new Border { BorderThickness = new Thickness(0, 1, 0, 0), Child = buttons };
        bar.SetResourceReference(Border.BorderBrushProperty, Line);
        DockPanel.SetDock(bar, Dock.Bottom);
        right.Children.Add(bar);
        page.Margin = new Thickness(32, 26, 32, 24);
        page.MaxWidth = 640;
        page.HorizontalAlignment = HorizontalAlignment.Left;
        scroll.VerticalScrollBarVisibility = ScrollBarVisibility.Auto;
        scroll.Focusable = false;
        scroll.Content = page;
        right.Children.Add(scroll);
        grid.Children.Add(right);
        return grid;
    }

    // ---- Looking back at finished steps. That changes nothing.

    void Look(Step? step) { looking = step.HasValue && step.Value < Now ? step : null; error = note = null; Draw(); }
    void StepBack()
    {
        if (removing) { removing = false; error = note = null; Draw(); }
        else if (Here > 0) Look(Here - 1);
    }

    // ---- Work. One thing at a time, with the buttons off.

    void Do(string what, Action work, Action then)
    {
        error = null;
        Busy(what);
        Exception problem = null;
        RunWorkerCompletedEventHandler end = delegate
        {
            Busy(null);
            if (problem != null) { error = problem.Message; note = null; }
            else if (then != null) then();
            Draw();
        };
        DoWorkEventHandler begin = delegate
        {
            try
            {
                if (work != null) work();
                facts = mac.Read(choices);
                if (useStick) sticks = mac.Sticks();
                bool saw = choices.DriverOk;
                choices.DriverOk = saw || Guide.DriverWorks(facts);
                if (choices.DriverOk != saw && choices.Accepted) mac.SaveChoices(choices);
            }
            catch (Exception e) { problem = e; }
        };
        if (atOnce) { begin(null, null); end(null, null); return; }
        BackgroundWorker worker = new BackgroundWorker();
        worker.DoWork += begin;
        worker.RunWorkerCompleted += end;
        worker.RunWorkerAsync();
    }

    void Busy(string what)
    {
        bool on = what != null;
        doing.Text = what ?? "";
        busy.Visibility = on ? Visibility.Visible : Visibility.Collapsed;
        page.IsEnabled = remove.IsEnabled = back.IsEnabled = steps.IsEnabled = !on;
        if (on) main.IsEnabled = other.IsEnabled = false;
    }

    public void Refresh() { note = null; Do("Looking at the Mac", null, null); }
    void Save(string what, Action work) { note = null; Do(what, delegate { if (work != null) work(); mac.SaveChoices(choices); }, null); }

    void Restart()
    {
        note = null;
        Do("Restarting", delegate { mac.Restart(); }, delegate
        {
            if (mac.Pretend) note = "Preview: the Mac has restarted, and you picked EFI Boot.";
            else Close();
        });
    }

    void CopyReport()
    {
        string text = null;
        note = null;
        Do("Collecting the report", delegate { text = mac.Report(facts, choices); }, delegate
        {
            if (!atOnce) Clipboard.SetText(text);
            note = "The report is on the clipboard. It has no names or serial numbers; please read it before you post it.";
        });
    }

    // ---- Building blocks

    static TextBlock Text(string text, string colour = Ink, double size = 14)
    {
        TextBlock t = new TextBlock { TextWrapping = TextWrapping.Wrap, LineHeight = size * 1.5, FontSize = size };
        t.SetResourceReference(TextBlock.ForegroundProperty, colour);
        string[] parts = text.Split('*');               // *bold*
        for (int i = 0; i < parts.Length; i++)
        {
            Run run = new Run(parts[i]);
            if (i % 2 == 1) run.FontWeight = FontWeights.SemiBold;
            t.Inlines.Add(run);
        }
        return t;
    }
    void Head(string text) { TextBlock t = Text(text, Ink, 24); t.FontWeight = FontWeights.SemiBold; t.LineHeight = 32; t.Margin = new Thickness(0, 0, 0, 12); page.Children.Insert(0, t); }
    void Para(string text, string colour = Ink) { TextBlock t = Text(text, colour); t.Margin = new Thickness(0, 0, 0, 14); page.Children.Add(t); }
    void Part(string text) { TextBlock t = Text(text, Ink, 15); t.FontWeight = FontWeights.SemiBold; t.Margin = new Thickness(0, 8, 0, 8); page.Children.Add(t); }

    static void Box(Panel where, string text, string ink, string back)
    {
        Border box = new Border { CornerRadius = new CornerRadius(5), Padding = new Thickness(14, 10, 14, 11), Margin = new Thickness(0, 0, 0, 16), Child = Text(text, ink) };
        box.SetResourceReference(Border.BackgroundProperty, back);
        where.Children.Add(box);
    }
    void Warning(string text) { Box(page, text, Warn, WarnBack); }

    void List(params string[] items)
    {
        Grid grid = new Grid { Margin = new Thickness(0, 0, 0, 14) };
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(28) });
        grid.ColumnDefinitions.Add(new ColumnDefinition());
        for (int i = 0; i < items.Length; i++)
        {
            grid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
            TextBlock number = Text((i + 1) + ".", Soft), text = Text(items[i]);
            text.Margin = number.Margin = new Thickness(0, 0, 0, 7);
            Grid.SetRow(number, i); Grid.SetRow(text, i); Grid.SetColumn(text, 1);
            grid.Children.Add(number); grid.Children.Add(text);
        }
        page.Children.Add(grid);
    }

    void Row(bool fine, string what, string state, string ifNot)
    {
        Grid grid = new Grid { Margin = new Thickness(0, 0, 0, 9) };
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(28) });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(170) });
        grid.ColumnDefinitions.Add(new ColumnDefinition());
        TextBlock mark = Text(fine ? "\u2713" : "!", fine ? Good : ifNot), name = Text(what), text = Text(state, fine ? Soft : ifNot);
        mark.FontWeight = FontWeights.Bold;
        Grid.SetColumn(name, 1); Grid.SetColumn(text, 2);
        grid.Children.Add(mark); grid.Children.Add(name); grid.Children.Add(text);
        page.Children.Add(grid);
    }

    CheckBox Tick(string text, bool on, Action<bool> changed)
    {
        CheckBox box = new CheckBox { Content = Text(text), IsChecked = on || Review, IsEnabled = !Review, Margin = new Thickness(0, 4, 0, 14), VerticalContentAlignment = VerticalAlignment.Top };
        box.Checked += delegate { changed(true); };
        box.Unchecked += delegate { changed(false); };
        page.Children.Add(box);
        return box;
    }

    void Links(params object[] pairs)
    {
        WrapPanel panel = new WrapPanel { Margin = new Thickness(0, 0, 0, 12) };
        for (int i = 0; i < pairs.Length; i += 2)
        {
            string address = (string)pairs[i + 1];
            Button b = new Button { Content = pairs[i], Style = (Style)Resources["Plain"], Margin = new Thickness(0, 0, 10, 6) };
            b.Click += delegate { Do("Opening", delegate { mac.Open(address); }, null); };
            panel.Children.Add(b);
        }
        page.Children.Add(panel);
    }

    void Set(Button button, string text, Action work, bool on)
    {
        button.Content = text;
        button.Visibility = text == null ? Visibility.Collapsed : Visibility.Visible;
        button.IsEnabled = on;
        if (button == main) mainWork = work; else otherWork = work;
    }
    void Buttons(string first, Action firstWork, bool firstOn, string second, Action secondWork)
    {
        if (Review)
        {
            Set(main, "Next", delegate { Look(Here + 1); }, true);
            Set(other, Here + 1 < Now ? "Go to the current step" : null, delegate { Look(null); }, true);
            return;
        }
        Set(main, first, firstWork, firstOn);
        Set(other, second, secondWork, true);
    }

    static string Read(object o)
    {
        TextBlock t = o as TextBlock;
        if (t != null) { string s = ""; foreach (Inline i in t.Inlines) { Run r = i as Run; if (r != null) s += r.Text; } return s + "\n"; }
        string all = "";
        Panel p = o as Panel;
        if (p != null) foreach (object child in p.Children) all += Read(child);
        Border b = o as Border;
        if (b != null) all += Read(b.Child);
        ContentControl c = o as ContentControl;
        if (c != null) all += c.Content is string ? (string)c.Content + "\n" : Read(c.Content);
        return all;
    }

    // ---- Pages

    void Draw()
    {
        Now = Guide.Next(facts, choices);
        if (Review && (looking.Value >= Now || !MayLook)) looking = null;
        back.Visibility = removing || (MayLook && Here > 0) ? Visibility.Visible : Visibility.Collapsed;
        steps.Children.Clear();
        for (int i = 0; i < Guide.Titles.Length; i++)
        {
            bool here = !removing && i == (int)Here, done = i < (int)Now;
            Border row = new Border { Padding = new Thickness(21, 7, 12, 7), BorderThickness = new Thickness(3, 0, 0, 0) };
            if (here)
            {
                row.SetResourceReference(Border.BorderBrushProperty, Accent);
                row.SetResourceReference(Border.BackgroundProperty, Back);
            }
            StackPanel line = new StackPanel { Orientation = Orientation.Horizontal };
            TextBlock mark = Text(done ? "\u2713" : (i + 1).ToString(), done ? Good : here ? Accent : Soft), text = Text(Guide.Titles[i], here || done ? Ink : Soft);
            mark.Width = 24;
            if (here) text.FontWeight = FontWeights.SemiBold;
            line.Children.Add(mark); line.Children.Add(text);
            row.Child = line;
            // Finished steps can be opened again, and from there the current one.
            if (here || !MayLook || i > (int)Now) { steps.Children.Add(row); continue; }
            Step target = (Step)i;
            Button open = new Button { Content = row, Style = (Style)Resources["Step"] };
            open.Click += delegate { Look(target); };
            steps.Children.Add(open);
        }
        remove.Visibility = removing || !choices.Accepted ? Visibility.Collapsed : Visibility.Visible;
        page.Children.Clear();
        scroll.ScrollToTop();
        if (Review) Box(page, "You are looking back at a finished step. It stays finished.", Accent, NoteBack);
        if (note != null) Box(page, note, Accent, NoteBack);
        if (error != null) Box(page, "*That did not work.* " + error, Bad, BadBack);
        if (removing) PageRemove();
        else switch (Here)
        {
            case Step.Welcome: PageWelcome(); break;
            case Step.Check: PageCheck(); break;
            case Step.Security: PageSecurity(); break;
            case Step.Place: PagePlace(); break;
            case Step.FirstStart: PageFirstStart(); break;
            case Step.Driver: PageDriver(); break;
            case Step.Screen: PageScreen(); break;
            case Step.Brightness: PageBrightness(); break;
            default: PageDone(); break;
        }
    }

    void PageWelcome()
    {
        Head("Run your screen on the Intel GPU");
        Para("This guide sets up a MacBookPro16,1 so that Windows can start with the built-in screen on the Intel GPU. The AMD GPU stays available for games. You need a few restarts, and macOS for one or two steps.");
        Para("You choose the GPU when the Mac starts, in Apple's boot menu. A normal start stays on AMD, as it is now.");
        Warning("*This is experimental.* It has been tested on one Mac. The screen can stay black at the first try. The guide then restarts the Mac after five minutes; if that does not happen, hold the power button for 10 seconds. The next normal start is on AMD again.");
        Tick("I have a backup, and I try this at my own risk.", false, delegate(bool on) { main.IsEnabled = on; });
        Buttons("Start", delegate { choices.Accepted = true; Save("Looking at the Mac", null); }, false, null, null);
    }

    void PageCheck()
    {
        Head("Check this Mac");
        List<string> blockers = Guide.Blockers(facts);
        Row(facts.Model == Guide.Model, "Mac", facts.Model == "" ? "unknown" : facts.Model, Bad);
        Row(facts.Build >= 22000, "Windows", facts.Build >= 22000 ? "11, build " + facts.Build : "build " + facts.Build + ", too old", Bad);
        Row(facts.AdminIsUser, "Account", facts.AdminIsUser ? "administrator" : "not the administrator", Bad);
        Row(!facts.SecureBoot, "Secure Boot", facts.SecureBoot ? "on; the next page is about that" : "off", Warn);
        if (!Review && blockers.Count > 0 && !(facts.SecureBoot && blockers.Count == 1))
        {
            Part("This Mac cannot be used");
            foreach (string b in blockers) Para(b);
            Buttons("Check again", Refresh, true, null, null);
            return;
        }
        Row(!facts.FastStartup, "Fast Startup", facts.FastStartup ? "on" : "off", Warn);
        bool never = facts.HibernateAc == 0 && facts.HibernateDc == 0;
        Row(never, "Hibernation", never ? "not by itself" : "on battery " + Hours(facts.HibernateDc) + ", on the charger " + Hours(facts.HibernateAc), Warn);
        if (Guide.SettingsFine(facts))
        {
            Para("Everything is fine.");
            Buttons("Continue", delegate { choices.Checked = true; Save("Saving", null); }, true, null, null);
            return;
        }
        bool two = facts.FastStartup && !never;
        string turnOff = two ? "Turn both off" : "Turn it off";
        Part(two ? "Two settings to change" : "One setting to change");
        Para("Fast Startup and automatic hibernation make Windows continue an old session. If that session began on one GPU and the Mac wakes up on the other, Windows can hang and unsaved work is lost.");
        if (Review)
        {
            Para("You kept your settings. You can still change that:");
            Button fix = new Button { Content = turnOff, Style = (Style)Resources["Plain"], HorizontalAlignment = HorizontalAlignment.Left, Margin = new Thickness(0, 0, 0, 14) };
            fix.Click += delegate { Save("Changing the settings", delegate { mac.FixSettings(choices); }); };
            page.Children.Add(fix);
        }
        Para("Without them, a long sleep uses a little more battery. Windows still hibernates when the battery is nearly empty. \"Remove everything\" brings your old settings back.");
        Buttons(turnOff, delegate { choices.Checked = true; Save("Changing the settings", delegate { mac.FixSettings(choices); }); }, true,
            "Keep my settings", delegate { choices.Checked = true; Save("Saving", null); });
    }

    static string Hours(int minutes) { return minutes == 0 ? "never" : "after " + (minutes % 60 == 0 ? minutes / 60 + " h" : minutes + " min"); }

    void PageSecurity()
    {
        Head("Allow the loader to start");
        Para("The loader is a small program that starts before Windows. Apple has not signed it, so the Mac has to be told once that it may run.");
        List("Restart, and hold *Command-R* until the Apple logo appears. On a PC keyboard that is *Windows-R*.",
            "In the menu bar, open *Utilities > Startup Security Utility*.",
            "Under Secure Boot choose *No Security*.",
            "Under Allowed Boot Media allow *external or removable media*. That is only needed for a USB stick.",
            "Start Windows again and open this program.");
        Warning("*This lowers the protection of the whole Mac*, also for macOS: it then starts systems without checking who made them.");
        if (!Review && facts.SecureBoot)
        {
            Para("Windows says that Secure Boot is still on.", Bad);
            Buttons("Check again", Refresh, true, null, null);
            return;
        }
        Tick("I have done this.", false, delegate(bool on) { main.IsEnabled = on; });
        Buttons("Continue", delegate { choices.Security = true; Save("Saving", null); }, false, null, null);
    }

    void PagePlace()
    {
        Head("Where to put the loader");
        if (Review)
        {
            Row(true, "Place", choices.Drive == "" ? "partition GPUINTEL on the Mac itself" : "USB stick " + choices.Drive + ":", Warn);
            Row(true, "Loader", facts.Loader == "intel" ? "there; it gives the screen to Intel" : "there; it leaves the screen on AMD", Warn);
            Para("The loader is the file EFI\\BOOT\\BOOTX64.EFI there. macOS, Windows and Apple's own boot files are not changed.");
            Para("To use another place, choose \"Remove everything\" and start again.");
            Buttons(null, null, true, null, null);
            return;
        }
        string screen = Guide.WantedLoader(facts, choices);
        RadioButton inside = new RadioButton { GroupName = "place", Content = Text("*On the Mac itself.* On a small partition of its own. Nothing to plug in later."), IsChecked = !useStick, Margin = new Thickness(0, 2, 0, 8) };
        RadioButton stick = new RadioButton { GroupName = "place", Content = Text("*On a USB stick.* Good for a first try. You need the stick for every start on Intel."), IsChecked = useStick, Margin = new Thickness(0, 0, 0, 16) };
        inside.Checked += delegate { useStick = false; choices.Drive = ""; Refresh(); };
        stick.Checked += delegate { useStick = true; Refresh(); };
        page.Children.Add(inside);
        page.Children.Add(stick);

        if (useStick)
        {
            if (sticks.Count == 0)
            {
                Para("No USB stick found. Plug one in that is formatted as FAT32. This program does not format it.", Warn);
                Buttons("Check again", Refresh, true, null, null);
                return;
            }
            Part("USB stick");
            string drive = sticks[0].Substring(0, 1);
            foreach (string s in sticks)
            {
                string letter = s.Substring(0, 1);
                RadioButton one = new RadioButton { Content = Text(s), GroupName = "stick", IsChecked = letter == drive, Margin = new Thickness(0, 0, 0, 8) };
                one.Checked += delegate { drive = letter; };
                page.Children.Add(one);
            }
            Para("It must be FAT32. Files on it stay. If the stick can already start something else, such as a Windows installer, the program stops and changes nothing.");
            Buttons("Copy the loader", delegate
            {
                choices.Drive = drive;
                Save("Copying the loader", delegate { mac.PutLoader(screen, choices); });
            }, true, "Check again", Refresh);
            return;
        }
        if (facts.Loader == null)
        {
            Part("Make the partition in macOS");
            List("Start macOS and open *Disk Utility*. Choose *View > Show All Devices*.",
                "Select the internal disk at the very top, then *Partition* and the *+* button. Choose *Add Partition*.",
                "Name *GPUINTEL*, format *MS-DOS (FAT)*, size *500 MB*. Click Apply.",
                "Start Windows again and open this program.");
            Para(facts.PlaceError.StartsWith("Found 0 ") ? "The partition is not there yet." : facts.PlaceError, Soft);
            Buttons("Check again", Refresh, true, null, null);
            return;
        }
        if (facts.Loader == "foreign")
        {
            Para("There is another boot file on the partition. This program does not replace it.", Bad);
            Buttons("Check again", Refresh, true, null, null);
            return;
        }
        Row(true, "Partition GPUINTEL", facts.Loader == "none" ? "found, still empty" : "found, with another version of the loader", Warn);
        Para("The loader is one file on this partition. macOS, Windows and Apple's own boot files are not changed.");
        Buttons("Copy the loader", delegate { choices.Drive = ""; Save("Copying the loader", delegate { mac.PutLoader(screen, choices); }); }, true, "Check again", Refresh);
    }

    void PickList()
    {
        List("The Mac restarts. Hold *Option* (*Alt* on a PC keyboard) at once, until you see icons.",
            "Pick *EFI Boot* with the arrow keys and press Return." + (choices.Drive == "" ? "" : " Leave the stick in."),
            "*Do not hold Control* while you pick. That would make it the choice for every start.");
    }

    void PageFirstStart()
    {
        Head("First start with the loader");
        Para("Windows cannot see the Intel GPU in a normal start. The loader makes it visible. *The screen stays on AMD this time*, so that you can install the Intel driver.");
        PickList();
        Para("This program opens again after you sign in. If you still see this page then, the Mac did not start through the loader: hold Option a little earlier.", Soft);
        Para("Save your work first. A photo of this page helps.");
        Buttons("Restart now", Restart, true, "Check again", Refresh);
    }

    void PageDriver()
    {
        Head("Install the Intel driver");
        if (!facts.IntelVisible) Row(true, "Intel GPU", "not visible in this start on AMD; it worked before", Warn);
        else Row(true, "Intel GPU", "visible to Windows", Warn);
        if (!facts.IntelVisible) { }
        else if (Guide.DriverWorks(facts)) Row(true, "Driver", "works, version " + facts.IntelDriver, Warn);
        else if (facts.IntelDriver == null) Row(false, "Driver", "not installed", Warn);
        else Row(false, "Driver", "version " + facts.IntelDriver + ", but Windows reports problem " + facts.IntelProblem, Bad);
        Para("Windows Update may install it by itself in a few minutes. Otherwise take it from Intel: download the file that ends in .exe and run it.");
        Links("Open Windows Update", "ms-settings:windowsupdate", "Open Intel's page", IntelPage);
        Para("If the installer asks for a restart, hold Option and pick *EFI Boot* again. Otherwise the Intel GPU disappears and this guide goes one step back.");
        Para("Tested with version 31.0.101.2141.", Soft);
        Buttons("Check again", Refresh, true, null, null);
    }

    void PageScreen()
    {
        if (Review)
        {
            Head("Give the screen to Intel");
            Row(true, "Screen on Intel", "you said that you can see it", Warn);
            Para("For each start on Intel:");
            PickList();
            Para("The screen is black until the sign-in screen appears. The Windows logo is not shown.");
            Buttons(null, null, true, null, null);
            return;
        }
        if (facts.ScreenOnIntel)
        {
            Head("Can you read this?");
            Para("Then it works: this picture comes from the Intel GPU.");
            Warning("*Click Yes now.* Otherwise the Mac restarts by itself within five minutes, in case the screen is black.");
            Buttons("Yes, the screen works", delegate { choices.ScreenOk = true; Save("Stopping the restart", delegate { mac.SawScreen(facts); }); }, true, null, null);
            return;
        }
        if (facts.Tried)
        {
            Head("The screen did not stay on Intel");
            Para("The Mac started on Intel, but nobody clicked Yes, so it restarted. Now it runs on AMD again, and nothing is broken.");
            Para("Was the screen black all the time? Then please send us the report. It says what the drivers did. If you could see the sign-in screen, you only have to be faster: sign in and click Yes.");
            if (IssuePage != "") Links("Open the report page", IssuePage);
            Buttons("Try again", Prepare, true, "Copy the report", CopyReport);
            return;
        }
        if (facts.Armed && facts.Loader == "intel")
        {
            Head("The Mac started on AMD");
            Para("Everything is prepared, but this start did not go through the loader. Please try once more.");
            PickList();
            Buttons("Restart now", Restart, true, null, null);
            return;
        }
        Head("Give the screen to Intel");
        Row(true, "Intel driver", "works, version " + (facts.IntelDriver ?? "installed"), Warn);
        Para("The next start gives the built-in screen to the Intel GPU.");
        PickList();
        Para("*The screen is black* until the sign-in screen appears. The Windows logo is not shown. Sign in, and this program asks whether you can see it.");
        Warning("*Safety net:* unless you click Yes, the Mac restarts by itself five minutes after the start and is back on AMD. If it stays black for longer, hold the power button for 10 seconds.");
        Para("Save your work first. A photo of this page helps.");
        Buttons("Prepare and restart", Prepare, true, null, null);
    }

    void Prepare()
    {
        note = null;
        // The safety net first: without it the loader stays the one that keeps the screen on AMD.
        Do("Preparing", delegate { mac.Arm(); mac.PutLoader("intel", choices); }, Restart);
    }

    void PageBrightness()
    {
        Head("Make the brightness keys work");
        if (Review) Row(true, "Brightness program", "set up", Warn);
        Para("Windows passes the brightness to the Intel GPU, but in this Mac another chip drives the backlight. A small program passes it on.");
        Para("It is copied to C:\\Program Files\\gmux-win, starts when you sign in, and needs administrator rights. In a start on AMD it ends by itself.");
        Buttons("Set it up", delegate { Save("Setting up the brightness keys", delegate { mac.SetBrightness(); }); }, true, null, null);
    }

    void PageDone()
    {
        Head("Ready");
        Row(true, "Now", facts.ScreenOnIntel ? "the screen runs on Intel" : "the screen runs on AMD", Warn);
        Row(true, "Brightness keys", "set up", Warn);
        Part("Every day");
        Para("*For Intel:* restart, hold Option, pick EFI Boot." + (choices.Drive == "" ? "" : " Plug in the stick before."));
        Para("*For AMD:* just start the Mac.");
        Para("Hold *Control* while you pick an icon to make it the choice for every start. The other one is then under Option.");
        Part("Good to know");
        Para("Not tested yet: hibernation, closing the lid, sleep for hours, and external screens in a start on Intel. Games run on AMD in both cases. At rest, Intel did not save battery in our measurements.");
        Para("Please send a test report, also if everything works. That is how we learn whether other Macs behave the same.");
        if (IssuePage != "") Links("Open the report page", IssuePage);
        Buttons("Finish", delegate { Do("Tidying up", delegate { mac.Finish(); }, delegate { if (!atOnce) Close(); }); }, true, "Copy the report", CopyReport);
    }

    void PageRemove()
    {
        Head("Remove everything");
        Para("This takes out the loader, the brightness program and the safety restart, and brings back the Windows settings that this program changed.");
        if (choices.Drive == "") Para("The empty partition GPUINTEL stays. Delete it in macOS with Disk Utility.");
        else Para("Plug in the USB stick first.");
        Para("The Intel driver stays; it does nothing in a normal start. To undo \"No Security\", use Startup Security Utility in macOS Recovery.");
        if (facts.ScreenOnIntel) Warning("The Mac runs on Intel now. Restart afterwards; until then the brightness keys do not work.");
        Buttons("Remove", delegate
        {
            string problems = "";
            note = null;
            Do("Removing", delegate { problems = mac.Remove(choices); }, delegate
            {
                if (problems != "") { error = problems; return; }
                removing = false;
                choices = new Choices { Theme = choices.Theme };
                note = "Everything is removed.";
            });
        }, true, null, null);
    }
}
