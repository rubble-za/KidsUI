// The KidsUI Wizard window. C# 5 syntax and ASCII.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text.RegularExpressions;
using System.Threading;
using System.Windows.Forms;

static class Program
{
    [STAThread]
    static void Main()
    {
        Application.EnableVisualStyles();
        Application.SetCompatibleTextRenderingDefault(false);
        try
        {
            Engine.Start(Backend.Create());
            Application.Run(new Wizard());
        }
        catch (Exception e)
        {
            Engine.Log(e.ToString());
            MessageBox.Show(Engine.Inner(e).Message + "\n\nDetails are in " + Engine.LogPath, "KidsUI Wizard", MessageBoxButtons.OK, MessageBoxIcon.Warning);
        }
    }
}

static class Look
{
    public static readonly Color Back = Color.FromArgb(238, 241, 236), Panel = Color.White, Ink = Color.FromArgb(29, 42, 38), Soft = Color.FromArgb(91, 105, 100),
        Line = Color.FromArgb(211, 218, 212), Go = Color.FromArgb(15, 107, 79), Tint = Color.FromArgb(227, 240, 234), Warn = Color.FromArgb(125, 68, 0),
        WarnBack = Color.FromArgb(253, 240, 219), Bad = Color.FromArgb(163, 36, 27), BadBack = Color.FromArgb(251, 230, 227);
    public static float Scale = 1;
    public static int Px(int n) { return (int)Math.Round(n * Scale); }
    public static readonly string Face = SystemFonts.MessageBoxFont.FontFamily.Name;
    public static Font Text(float size, bool bold) { return new Font(Face, size, bold ? FontStyle.Bold : FontStyle.Regular); }
    public static readonly Font Normal = Text(10, false), Strong = Text(10, true), Small = Text(9, false), Title = Text(16, true), Head = Text(11, true);
}

// A large choice with a title and one line of explanation. Works with mouse, arrow keys and screen readers.
class Tile : RadioButton
{
    public string Title, Info;
    public Tile() { SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer | ControlStyles.ResizeRedraw, true); Cursor = Cursors.Hand; AutoSize = false; }
    protected override void OnPaint(PaintEventArgs e)
    {
        Graphics g = e.Graphics; g.Clear(Look.Panel);
        Rectangle r = new Rectangle(1, 1, Width - 3, Height - 3);
        using (SolidBrush b = new SolidBrush(Checked ? Look.Tint : Look.Panel)) g.FillRectangle(b, r);
        using (Pen p = new Pen(Checked || Focused ? Look.Go : Look.Line, Checked ? 2 : 1)) g.DrawRectangle(p, r);
        int pad = Look.Px(11), dot = Look.Px(14);
        g.SmoothingMode = SmoothingMode.AntiAlias;
        using (Pen p = new Pen(Checked ? Look.Go : Look.Soft, 1.5f)) g.DrawEllipse(p, pad, pad + 2, dot, dot);
        if (Checked) using (SolidBrush b = new SolidBrush(Look.Go)) g.FillEllipse(b, pad + dot / 4f, pad + 2 + dot / 4f, dot / 2f, dot / 2f);
        int x = pad + dot + Look.Px(9), w = Width - x - pad;
        TextRenderer.DrawText(g, Title, Look.Strong, new Rectangle(x, pad - 1, w, Look.Px(24)), Look.Ink, TextFormatFlags.Left | TextFormatFlags.NoPrefix);
        TextRenderer.DrawText(g, Info, Look.Small, new Rectangle(x, pad + Look.Px(23), w, Height - pad - Look.Px(25)), Look.Soft, TextFormatFlags.Left | TextFormatFlags.WordBreak | TextFormatFlags.NoPrefix);
        if (Focused && ShowFocusCues) ControlPaint.DrawFocusRectangle(g, Rectangle.Inflate(r, -4, -4));
    }
}

class Bar : Control
{
    double part; bool known; int tick;
    public Bar() { SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer, true); SetStyle(ControlStyles.Selectable, false); AccessibleRole = AccessibleRole.ProgressBar; }
    public void Set(bool isKnown, double value) { known = isKnown; part = Math.Max(0, Math.Min(1, value)); tick++; AccessibleName = known ? "Progress " + (int)(part * 100) + " percent" : "Working"; Invalidate(); }
    protected override void OnPaint(PaintEventArgs e)
    {
        e.Graphics.Clear(Look.Line);
        using (SolidBrush b = new SolidBrush(Look.Go))
            if (known) e.Graphics.FillRectangle(b, 0, 0, (int)(Width * part), Height);
            else { int w = Width / 4, span = Width - w, x = tick * Look.Px(24) % (2 * span); e.Graphics.FillRectangle(b, x > span ? 2 * span - x : x, 0, w, Height); }
    }
}

class Wizard : Form
{
    const string Firmware = "https://drive.google.com/drive/folders/1OVjDih5QfxRxHaIzsIAjPPD2E4nK2bZ8?usp=sharing";
    const string FirmwarePage = "https://anbernic.com/pages/system-update";
    static readonly Dictionary<string, string> Kinds = new Dictionary<string, string> { { "muos", "muOS card" }, { "anbernic", "Anbernic system" }, { "anbernic-ready", "Anbernic system with KidsUI" },
        { "kidsui", "KidsUI games card" }, { "blank", "No readable files" }, { "other", "Other files" } };

    string page = "Setup", mode = "", slot = "", action = "", image = "", result = "", error = "";
    List<CardInfo> cards = new List<CardInfo>(); CardInfo card;
    bool looking, running; int lookId;
    readonly Label steps = new Label(); readonly Panel body = new Panel(), foot = new Panel();
    readonly System.Windows.Forms.Timer clock = new System.Windows.Forms.Timer { Interval = 500 }, plugged = new System.Windows.Forms.Timer { Interval = 1500 };
    TableLayoutPanel list; Bar bar; Label title, detail; string lastStep = ""; long lastDone; DateTime since;

    bool Sys { get { return action == "sd1-full" || action == "one-full"; } }
    bool Erases { get { return action.EndsWith("-full"); } }
    static string Bytes(long n) { return n >= 1000000000 ? (n / 1e9).ToString(n < 10000000000 ? "0.0" : "0") + " GB" : n / 1000000 + " MB"; }
    static string CardText(CardInfo c)
    {
        string v = string.Join(", ", c.Volumes.Select(x => (x.Root.TrimEnd('\\') + " " + x.Label).Trim()));
        return (c.Name == "" ? "Card" : c.Name) + ", " + Bytes(c.Size) + ": " + (v == "" ? Kinds[c.Kind].ToLower() : v);
    }

    public Wizard()
    {
        using (Graphics g = CreateGraphics()) Look.Scale = g.DpiX / 96f;
        Text = "KidsUI Wizard " + BuildInfo.Version; Font = Look.Normal; BackColor = Look.Back; ForeColor = Look.Ink; AutoScaleMode = AutoScaleMode.None;
        ClientSize = new Size(Look.Px(720), Look.Px(600)); FormBorderStyle = FormBorderStyle.FixedSingle; MaximizeBox = false; StartPosition = FormStartPosition.CenterScreen;
        try { Icon = Icon.ExtractAssociatedIcon(Assembly.GetExecutingAssembly().Location); } catch (Exception) { }
        steps.SetBounds(Look.Px(24), Look.Px(16), Look.Px(672), Look.Px(22)); steps.Paint += PaintSteps; Controls.Add(steps);
        body.SetBounds(Look.Px(24), Look.Px(50), Look.Px(672), Look.Px(476)); body.BackColor = Look.Panel; body.AutoScroll = true; Controls.Add(body);
        foot.SetBounds(Look.Px(24), Look.Px(538), Look.Px(672), Look.Px(46)); Controls.Add(foot);
        clock.Tick += delegate { Progress(); };
        plugged.Tick += delegate { plugged.Stop(); if (page == "Card") LookForCards(); };
        Shown += delegate { Backend.Ready(this); };
        Go("Setup");
    }

    // Windows says when a card goes in or out.
    protected override void WndProc(ref Message m) { if (m.Msg == 0x0219) { plugged.Stop(); plugged.Start(); } base.WndProc(ref m); }

    protected override void OnFormClosing(FormClosingEventArgs e)
    {
        if (running && e.CloseReason == CloseReason.UserClosing)
        {
            e.Cancel = true;
            if (MessageBox.Show(this, "A card is being prepared. Stop it? The card will have to be prepared again.", Text, MessageBoxButtons.YesNo, MessageBoxIcon.Warning, MessageBoxDefaultButton.Button2) == DialogResult.Yes) CardWriter.Cancel = true;
        }
        base.OnFormClosing(e);
    }

    // ---- building blocks ----
    string[] Pages { get { return Sys ? new[] { "Setup", "Card", "System", "Confirm", "Prepare", "Done" } : new[] { "Setup", "Card", "Confirm", "Prepare", "Done" }; } }
    void PaintSteps(object o, PaintEventArgs e)
    {
        string[] p = Pages; int at = Array.IndexOf(p, page), gap = Look.Px(6), w = (steps.Width - gap * (p.Length - 1)) / p.Length;
        for (int i = 0; i < p.Length; i++)
        {
            using (SolidBrush b = new SolidBrush(i <= at ? Look.Go : Look.Line)) e.Graphics.FillRectangle(b, i * (w + gap), 0, w, Look.Px(4));
            TextRenderer.DrawText(e.Graphics, p[i], Look.Small, new Point(i * (w + gap) - 2, Look.Px(5)), i == at ? Look.Ink : Look.Soft);
        }
    }

    int Wide { get { return body.Width - Look.Px(64); } }
    void Go(string to) { page = to; error = ""; Draw(); }
    void Draw()
    {
        SuspendLayout(); body.SuspendLayout();
        foreach (Control c in body.Controls.Cast<Control>().Concat(foot.Controls.Cast<Control>()).ToList()) c.Dispose();
        body.Controls.Clear(); foot.Controls.Clear(); bar = null; title = null; detail = null;
        list = new TableLayoutPanel { ColumnCount = 1, AutoSize = true, AutoSizeMode = AutoSizeMode.GrowAndShrink, Location = new Point(Look.Px(22), Look.Px(18)), BackColor = Look.Panel };
        body.Controls.Add(list); body.AutoScrollPosition = Point.Empty;
        switch (page) { case "Setup": Setup(); break; case "Card": PickCard(); break; case "System": PickSystem(); break; case "Confirm": Confirm(); break; case "Prepare": Prepare(); break; default: Finished(); break; }
        steps.Text = "Step " + page; steps.ForeColor = Look.Back; steps.Invalidate();
        body.ResumeLayout(true); ResumeLayout(true);
    }

    T Add<T>(T c, int space) where T : Control { c.Margin = new Padding(0, 0, 0, Look.Px(space)); list.Controls.Add(c); return c; }
    Label Say(string t, Font f, Color c, int space) { return Add(new Label { Text = t, Font = f, ForeColor = c, AutoSize = true, MaximumSize = new Size(Wide, 0), UseMnemonic = false }, space); }
    void Heading(string t) { title = Say(t, Look.Title, Look.Ink, 8); title.Name = "title"; if (error != "") Note(error, Look.Bad, Look.BadBack, "error"); }
    void Note(string t, Color ink, Color back, string name)
    {
        Label l = new Label { Text = t, Name = name, ForeColor = ink, BackColor = back, AutoSize = true, MinimumSize = new Size(Wide, 0), MaximumSize = new Size(Wide, 0), Padding = new Padding(Look.Px(10)), UseMnemonic = false };
        Add(l, 10);
    }
    void Row(string k, string v)
    {
        TableLayoutPanel r = new TableLayoutPanel { ColumnCount = 2, AutoSize = true, AutoSizeMode = AutoSizeMode.GrowAndShrink };
        r.ColumnStyles.Add(new ColumnStyle(SizeType.Absolute, Look.Px(120)));
        r.Controls.Add(new Label { Text = k, ForeColor = Look.Soft, AutoSize = true, Margin = Padding.Empty });
        r.Controls.Add(new Label { Text = v, AutoSize = true, MaximumSize = new Size(Wide - Look.Px(125), 0), Margin = Padding.Empty, UseMnemonic = false });
        Add(r, 5);
    }
    static void Style(Button b, bool main)
    {
        b.FlatStyle = FlatStyle.Flat; b.UseVisualStyleBackColor = false; b.Cursor = Cursors.Hand;
        bool strong = main && b.Enabled;
        b.BackColor = strong ? Look.Go : main ? Look.Line : Look.Panel; b.ForeColor = strong ? Color.White : main ? Look.Soft : Look.Ink; b.FlatAppearance.BorderColor = strong ? Look.Go : Look.Soft;
    }
    Button Make(string name, string t, bool main, bool on, Action act)
    {
        Button b = new Button { Name = name, Text = t, Enabled = on, AutoSize = true, Font = Look.Strong, Padding = new Padding(Look.Px(10), Look.Px(3), Look.Px(10), Look.Px(3)), MinimumSize = new Size(0, Look.Px(38)) };
        Style(b, main); b.EnabledChanged += delegate { Style(b, main); };
        b.Click += delegate { try { act(); } catch (Exception e) { Engine.Log(e.ToString()); error = Engine.Inner(e).Message; Draw(); } };
        return b;
    }
    void Foot(Button[] left, Button[] right)
    {
        int x = 0; foreach (Button b in left) { foot.Controls.Add(b); b.Location = new Point(x, 0); x += b.PreferredSize.Width + Look.Px(8); }
        x = foot.Width; foreach (Button b in right.Reverse()) { foot.Controls.Add(b); x -= b.PreferredSize.Width; b.Location = new Point(x, 0); x -= Look.Px(8); }
    }
    static Button[] Set(params Button[] b) { return b; }
    void Tiles(int height, params object[] t)   // name, title, info, checked, action, ...
    {
        int n = t.Length / 5, gap = Look.Px(10); bool pair = height > 60;
        Panel p = new Panel { Width = Wide, Height = pair ? Look.Px(height) : n * Look.Px(height + 6) };
        for (int i = 0; i < n; i++)
        {
            string id = (string)t[i * 5]; Action act = (Action)t[i * 5 + 4];
            Tile c = new Tile { Name = id, Title = (string)t[i * 5 + 1], Info = (string)t[i * 5 + 2], Checked = (bool)t[i * 5 + 3], AccessibleName = t[i * 5 + 1] + ". " + t[i * 5 + 2] };
            if (pair) c.SetBounds(i * ((Wide - gap) / 2 + gap), 0, (Wide - gap) / 2, Look.Px(height)); else c.SetBounds(0, i * Look.Px(height + 6), Wide, Look.Px(height));
            c.CheckedChanged += delegate { if (c.Checked) { act(); BeginInvoke((Action)delegate { Draw(); Control again = body.Controls.Find(id, true).FirstOrDefault(); if (again != null) again.Focus(); }); } };
            p.Controls.Add(c);
        }
        Add(p, 12);
    }
    static void Open(string what) { Process.Start("explorer.exe", "\"" + what + "\""); }   // through Explorer, so a browser does not inherit administrator rights

    // ---- pages ----
    void Setup()
    {
        Heading("How many cards will the handheld use?");
        Tiles(86, "mode1", "One card", "Not recommended yet: leaves only about 2 GB for games.", mode == "1", (Action)delegate { mode = "1"; slot = ""; action = "one-full"; card = null; },
            "mode2", "Two cards", "Games and saves on their own card, saves backed up to the system card.", mode == "2", (Action)delegate { mode = "2"; slot = ""; action = ""; card = null; });
        if (mode == "2")
        {
            Say("Which one are you preparing now?", Look.Head, Look.Ink, 6);
            Tiles(82, "slot1", "SD1, the system card", "Goes in slot TF1.", slot == "1", (Action)delegate { slot = "1"; action = "sd1-full"; card = null; },
                "slot2", "SD2, the games card", "Goes in slot TF2. Holds KidsUI, games and saves.", slot == "2", (Action)delegate { slot = "2"; action = "sd2-full"; card = null; });
        }
        if (action != "")
        {
            Say("What should happen to the card?", Look.Head, Look.Ink, 6);
            string full = mode == "1" ? "one-full" : "sd" + slot + "-full", keep = mode == "1" ? "one-update" : slot == "1" ? "sd1-hook" : "sd2-update";
            Tiles(60, "full", slot == "2" ? "Format it and install KidsUI" : mode == "1" ? "Write the Anbernic system and install KidsUI" : "Write the Anbernic system and add KidsUI", "Erases the card. For a new card or a fresh start.", action == full, (Action)delegate { action = full; },
                "keep", slot == "1" ? "Only add the KidsUI start file" : "Only install or update KidsUI", slot == "2" ? "Keeps games and saves." : "Keeps everything. For a card that already has the Anbernic system.", action == keep, (Action)delegate { action = keep; });
        }
        Foot(Set(), Set(Make("next", "Choose card", true, action != "", delegate { Go("Card"); LookForCards(); })));
    }

    void LookForCards()
    {
        string keep = card == null ? null : card.Id; int id = ++lookId; looking = true; if (page == "Card") Draw();
        ThreadPool.QueueUserWorkItem(delegate
        {
            List<CardInfo> got = null; string bad = "";
            try { got = Engine.Cards(); } catch (Exception e) { Engine.Log(e.ToString()); bad = "Windows could not list the cards. " + Engine.Inner(e).Message; }
            if (IsHandleCreated) BeginInvoke((Action)delegate
            {
                if (id != lookId) return;
                looking = false; if (page != "Card") return;
                cards = got ?? new List<CardInfo>(); card = cards.FirstOrDefault(c => c.Id == keep); if (bad != "") error = bad; Draw();
            });
        });
    }

    const string BackupWarning = "This card holds the backup of your saved games, in the folder \"KidsUI backup\". Copy that folder to this PC first, or leave the games card as it is so the saves stay there.";

    void PickCard()
    {
        Heading("Choose the card");
        Say("Only removable cards and USB sticks are listed. Your PC's own drives are never shown.", Look.Normal, Look.Soft, 14);
        Say("Connected cards", Look.Strong, Look.Ink, 4);
        ComboBox box = Add(new ComboBox { Name = "cards", DropDownStyle = ComboBoxStyle.DropDownList, Width = Wide, AccessibleName = "Connected cards" }, 14);
        box.Items.Add(looking ? "Looking for cards..." : cards.Count == 0 ? "No card found. Put one in." : "Choose a card");
        if (!looking) foreach (CardInfo c in cards) box.Items.Add(CardText(c));
        box.SelectedIndex = looking || card == null ? 0 : cards.IndexOf(card) + 1; box.Enabled = !looking && cards.Count > 0;
        box.SelectedIndexChanged += delegate { card = box.SelectedIndex > 0 ? cards[box.SelectedIndex - 1] : null; BeginInvoke((Action)delegate { error = ""; Draw(); }); };
        bool ok = !looking && card != null;
        if (ok)
        {
            Row("Size", Bytes(card.Size)); Row("Contents", Kinds[card.Kind]); Row("Windows name", "Disk " + card.Number + " " + string.Join(" ", card.Volumes.Select(v => v.Root)));
            if (card.ReadOnly) { ok = false; Note("The card is write-protected. Slide the lock switch on the adapter to the other side, then refresh.", Look.Bad, Look.BadBack, "bad"); }
            else if (card.Kind == "muos" && !Erases) { ok = false; Note("This looks like your muOS card. It can't be used for this.", Look.Bad, Look.BadBack, "bad"); }
            else if (Sys && card.Size < 15000000000) { ok = false; Note("This card is too small. Use one of 16 GB or more.", Look.Bad, Look.BadBack, "bad"); }
            else if (card.Kind == "muos") Note("This looks like your muOS card. It is your way back if something goes wrong. Use a different card if you can.", Look.Warn, Look.WarnBack, "warn");
            else if (Erases && card.Kind != "blank") Note("There are files on this card. They will be erased.", Look.Warn, Look.WarnBack, "warn");
            if (ok && Erases && card.Backup) Note(BackupWarning, Look.Warn, Look.WarnBack, "backup");
        }
        Foot(Set(Make("back", "Back", false, true, delegate { Go("Setup"); }), Make("refresh", "Refresh", false, !looking, delegate { error = ""; LookForCards(); })),
            Set(Make("next", Sys ? "Choose system" : "Review", true, ok, delegate { Go(Sys ? "System" : "Confirm"); })));
    }

    void PickSystem()
    {
        Heading("Choose the Anbernic system");
        Say("Download the RG 40XXV file (EN16GB) from Anbernic. Leave it zipped.", Look.Normal, Look.Ink, 6);
        LinkLabel l = Add(new LinkLabel { Text = "Open Anbernic's download folder   or   their update page", AutoSize = true, LinkColor = Look.Go }, 16);
        l.Links.Clear(); l.Links.Add(0, 31, Firmware); l.Links.Add(l.Text.Length - 17, 17, FirmwarePage); l.LinkClicked += delegate(object o, LinkLabelLinkClickedEventArgs e) { Open((string)e.Link.LinkData); };
        if (image != "" && !File.Exists(image)) image = "";
        if (image == "") Say("No file chosen yet.", Look.Normal, Look.Soft, 10);
        else { Row("File", Path.GetFileName(image)); Row("Folder", Path.GetDirectoryName(image)); Row("Size", Bytes(new FileInfo(image).Length)); }
        Button choose = Add(Make("choose", image == "" ? "Choose file" : "Choose another file", image == "", true, ChooseFile), 14); choose.Margin = new Padding(0, Look.Px(4), 0, Look.Px(14));
        string flat = Regex.Replace(Path.GetFileName(image).ToUpperInvariant(), "[^A-Z0-9]", ""); bool wrong = flat.Contains("40XXH");
        if (wrong) Note("This is the image for the RG40XX H. Yours is the V, with one stick. It needs the 40XXV image.", Look.Bad, Look.BadBack, "bad");
        else if (image != "" && !flat.Contains("40XXV")) Note("The name does not mention 40XXV. Only continue if you are sure this is the Anbernic system for the RG40XX V.", Look.Warn, Look.WarnBack, "warn");
        Foot(Set(Make("back", "Back", false, true, delegate { Go("Card"); LookForCards(); })),
            Set(Make("next", "Review", true, image != "" && !wrong, delegate { Go("Confirm"); })));
    }

    // The app never looks for files itself. It only uses the one picked here.
    void ChooseFile() { string f = Backend.PickFile(this); if (f != null) { image = f; error = ""; Draw(); } }

    void Confirm()
    {
        Heading(Erases ? "Erase this card?" : "Ready to go?");
        Row("Card", CardText(card)); Row("Contents now", Kinds[card.Kind]);
        Row("Will do", action == "one-full" ? "Write the Anbernic system, use the full card, then install KidsUI" : action == "sd1-full" ? "Write the Anbernic system, use the full card, then add the KidsUI start file"
            : action == "sd1-hook" ? "Add the KidsUI start file" : action == "sd2-full" ? "Format as FAT32, then install KidsUI" : "Install KidsUI, keep games and saves");
        if (Sys) Row("System", Path.GetFileName(image)); Row("KidsUI", BuildInfo.Package);
        Button go = Make("start", Erases ? "Erase and prepare card" : "Prepare card", true, !Erases, StartJob);
        if (Erases)
        {
            Note("Everything on this card will be deleted and can't be recovered.", Look.Warn, Look.WarnBack, "warn");
            if (card.Backup) Note(BackupWarning, Look.Warn, Look.WarnBack, "backup");
            Say("Type ERASE to confirm", Look.Strong, Look.Ink, 4);
            TextBox t = Add(new TextBox { Name = "word", Width = Wide, AccessibleName = "Type ERASE to confirm" }, 6);
            t.TextChanged += delegate { go.Enabled = t.Text.Trim() == "ERASE"; }; ActiveControl = t;
        }
        Foot(Set(Make("back", "Back", false, true, delegate { if (Sys) Go("System"); else { Go("Card"); LookForCards(); } })), Set(go));
    }

    void StartJob()
    {
        if (Erases) { Control w = body.Controls.Find("word", true).FirstOrDefault(); if (w == null || w.Text.Trim() != "ERASE") throw new Exception("Type ERASE to confirm."); }
        Engine.Find(card.Id, card.Mark);
        CardWriter.Cancel = false; CardWriter.Done = 0; CardWriter.Total = 0; CardWriter.Written = 0; Engine.Step = "Starting"; lastStep = "";
        string a = action, id = card.Id, mark = card.Mark, img = image; running = true; Go("Prepare"); clock.Start(); Backend.StayAwake(true);
        Thread t = new Thread(delegate()
        {
            string r = "", bad = "";
            try { r = Engine.Job(a, id, mark, img); Engine.Log("Done: " + r); }
            catch (Exception e) { Engine.Log(e.ToString()); bad = Engine.Inner(e).Message; }
            BeginInvoke((Action)delegate
            {
                running = false; clock.Stop(); Backend.StayAwake(false);
                if (bad == "") { result = r; Go("Done"); } else { card = null; Go("Card"); error = bad; LookForCards(); }
                if (!ContainsFocus) Activate();
            });
        });
        t.Start();
    }

    void Prepare()
    {
        Heading("Starting"); Say("Leave the card in. Windows may offer to format a drive or say it can't be read. Choose Cancel.", Look.Normal, Look.Soft, 18);
        bar = Add(new Bar { Name = "bar", Size = new Size(Wide, Look.Px(14)) }, 8); detail = Say(" ", Look.Normal, Look.Soft, 0); detail.Name = "detail";
        Button stop = null; stop = Make("stop", "Stop", false, true, delegate { CardWriter.Cancel = true; stop.Enabled = false; stop.Text = "Stopping"; });
        Foot(Set(stop), Set()); Progress();
    }

    void Progress()
    {
        if (bar == null) return;
        long done = Interlocked.Read(ref CardWriter.Done), total = Interlocked.Read(ref CardWriter.Total); string s = Engine.Step;
        if (s != lastStep || done < lastDone) { lastStep = s; since = DateTime.UtcNow; lastDone = done; title.Text = s; }
        bool known = total > 0; double part = known ? Math.Min(1, (double)done / total) : 0, sec = (DateTime.UtcNow - since).TotalSeconds, rate = (done - lastDone) / Math.Max(sec, 1);
        bar.Set(known, part);
        detail.Text = !known ? " " : (int)(part * 100) + "%, " + Bytes(Interlocked.Read(ref CardWriter.Written)) + " written so far" + (sec > 8 && rate > 0 && total > done ? ", about " + Math.Max(1, Math.Round((total - done) / rate / 60)) + " min left in this stage" : "");
    }

    void Finished()
    {
        bool boot = result.EndsWith("boot-first"), one = result.StartsWith("one"), sd1 = result.StartsWith("sd1");
        Heading(boot ? "One more step for this card" : one ? "The card is ready" : sd1 ? "The system card is ready" : "The games card is ready");
        List<string> t = new List<string>();
        if (boot) Say("The system is written and checked, but Windows can't see its files until the handheld has started once.", Look.Normal, Look.Ink, 10);
        if (boot) t.AddRange(new[] { "Put this card in slot TF1 and leave TF2 empty. Switch on. The first start can take a few minutes.", "Check the picture, buttons and sound.",
            "In the settings, set the interface theme to \"old style\", not one of the \"MU\" styles. Then switch off." });
        if (boot) t.Add("Put the card back in the PC and open this app again. Choose " + (one ? "\"One card\" and \"Only install or update KidsUI\"." : "SD1 and \"Only add the KidsUI start file\"."));
        else if (sd1) t.AddRange(new[] { "Prepare the games card (SD2) as well, if you have not yet.", "Put this card in slot TF1 and the games card in TF2, then switch on. KidsUI installs itself.", "Always start with both cards in. With this card alone, the Anbernic menu opens.", "If the Anbernic menu opens instead, set its interface theme to \"old style\", not one of the \"MU\" styles, and restart the handheld." });
        else
        {
            t.AddRange(new[] { "Copy your games into the matching folders under Roms.", "PlayStation games also need a BIOS file in Bios\\PS." });
            if (one) t.AddRange(new[] { "Eject the card, put it in slot TF1 and leave TF2 empty. Switch on. KidsUI installs itself.", "If the Anbernic menu opens instead, set its interface theme to \"old style\", not one of the \"MU\" styles, and restart the handheld." });
            else t.Add("Eject the card and put it in slot TF2, with the system card in TF1.");
        }
        for (int i = 0; i < t.Count; i++) Say((i + 1) + ".  " + t[i], Look.Normal, Look.Ink, 9);
        List<Button> left = new List<Button>();
        if (!boot && !sd1) left.Add(Make("roms", "Open Roms folder", false, true, delegate
        {
            CardVolume v = Engine.Disk.Volumes(Engine.Find(card.Id, null).Number, false).FirstOrDefault(x => Directory.Exists(Path.Combine(x.Root, "Roms")));
            if (v == null) throw new Exception("The card is not connected."); Open(Path.Combine(v.Root, "Roms"));
        }));
        Button eject = null; eject = Make("eject", "Eject card", false, true, delegate { Engine.Disk.Eject(Engine.Find(card.Id, null).Number); eject.Enabled = false; eject.Text = "Safe to remove"; }); left.Add(eject);
        Foot(left.ToArray(), Set(Make("close", "Close", false, true, Close), Make("again", one || boot ? "Prepare another card" : sd1 ? "Prepare SD2" : "Prepare SD1", true, true, delegate
        {
            if (!one && !boot) { slot = sd1 ? "2" : "1"; action = "sd" + slot + "-full"; } card = null; Go("Setup");
        })));
    }
}
