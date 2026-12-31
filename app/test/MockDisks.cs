// Test stand-in: cards are image files in $KIDSUI_CARDS (Linux). Never compiled into the released program.
using System; using System.Collections.Generic; using System.Diagnostics; using System.IO; using System.Linq; using System.Text.RegularExpressions; using System.Windows.Forms;
static class Backend
{
    public static Disks Create() { return new MockDisks(); }
    static string next;   // the file the next "Choose file" click returns
    public static string PickFile(IWin32Window owner) { return next; }
    public static void StayAwake(bool on) { }
    // Remote control for the tests: one command per line on standard input, one answer per line.
    public static void Ready(Form w)
    {
        System.Threading.Thread t = new System.Threading.Thread(delegate()
        {
            string l; while ((l = Console.ReadLine()) != null) { string a = ""; try { a = (string)w.Invoke((Func<string>)delegate { return Do(w, l.Split('\t')); }); } catch (Exception e) { a = "ERR " + e.Message; } Console.WriteLine("> " + a.Replace("\n", " ")); }
        }); t.IsBackground = true; t.Start();
    }
    static IEnumerable<Control> All(Control c) { foreach (Control x in c.Controls) { yield return x; foreach (Control y in All(x)) yield return y; } }
    static string Do(Form w, string[] c)
    {
        if (c[0] == "file") { next = c[1] == "" ? null : c[1]; return "ok"; }
        if (c[0] == "text") return string.Join(" | ", All(w).Where(x => x is Label || x is Button).Select(x => x.Text));
        Control t = All(w).FirstOrDefault(x => x.Name == c[1]); if (c[0] == "has") return t != null ? "1" : "0"; if (t == null) return "ERR no " + c[1];
        switch (c[0])
        {
            case "get": return t.Text; case "on": return t.Enabled ? "1" : "0"; case "check": ((RadioButton)t).Checked = true; return "ok"; case "type": t.Text = c[2]; return "ok";
            case "click": if (!t.Enabled) return "ERR disabled"; ((Button)t).PerformClick(); return "ok"; case "items": return string.Join(";", ((ComboBox)t).Items.Cast<object>());
            case "pick": ComboBox b = (ComboBox)t; for (int i = 1; i < b.Items.Count; i++) if (b.Items[i].ToString().Contains(c[2])) { b.SelectedIndex = i; return "ok"; } return "ERR no item";
        }
        return "ERR";
    }
}
class MockDisks : Disks
{
    static readonly string C = Environment.GetEnvironmentVariable("KIDSUI_CARDS");
    static string Sh(string c) { using (Process p = Process.Start(new ProcessStartInfo("/bin/bash", "-c \"" + c.Replace("\"", "\\\"") + "\"") { UseShellExecute = false, RedirectStandardOutput = true })) { string o = p.StandardOutput.ReadToEnd(); p.WaitForExit(); return o; } }
    public override string PathOf(int n) { return C + "/card" + n + ".img"; }
    public override string Tar { get { return "/usr/bin/bsdtar"; } }
    public override void Refresh(int n) { } public override void Eject(int n) { }
    public override List<RawDisk> Raw() { return Directory.GetFiles(C, "card*.img").OrderBy(x => x).Select(f => { int n = int.Parse(Regex.Match(f, @"card(\d+)\.img$").Groups[1].Value);
        return new RawDisk { Number = n, Name = "Test Reader " + n, Size = new FileInfo(f).Length, Unique = "slot" + n, Table = Sh("head -c 512 '" + f + "' | sha256sum"), Sector = 512, ReadOnly = File.Exists(C + "/ro" + n) }; }).ToList(); }
    static List<long[]> Parts(string img) { return Regex.Matches(Sh("sfdisk -d '" + img + "' 2>/dev/null"), @"start=\s*(\d+), size=\s*(\d+), type=([\w-]+)").Cast<Match>().Select(m => new[] { long.Parse(m.Groups[1].Value) * 512, long.Parse(m.Groups[2].Value) * 512, m.Groups[3].Value.StartsWith("EBD0A0A2") ? 12 : m.Groups[3].Value.Length > 2 ? 131 : Convert.ToInt64(m.Groups[3].Value, 16) }).ToList(); }
    public override List<CardVolume> Volumes(int n, bool assign)
    {
        List<CardVolume> r = new List<CardVolume>(); int i = 0;
        foreach (long[] p in Parts(PathOf(n)))
        {
            i++; if (p[2] != 12) continue; string dir = C + "/v" + n + "_" + i; if (Directory.Exists(dir)) Directory.Delete(dir, true); Directory.CreateDirectory(dir);
            Sh("mcopy -s -n -Q -i '" + PathOf(n) + "@@" + p[0] + "' '::*' '" + dir + "' 2>/dev/null");
            r.Add(new CardVolume { Root = dir, Label = Regex.Match(Sh("mlabel -s -i '" + PathOf(n) + "@@" + p[0] + "' :: 2>/dev/null"), @"label is (\w+)").Groups[1].Value, Size = p[1], Free = 1 });
        }
        return r;
    }
    public override void Sync(string root) { Match m = Regex.Match(root, @"v(\d+)_(\d+)$"); string img = PathOf(int.Parse(m.Groups[1].Value)); Sh("shopt -s dotglob; cd '" + root + "' && mcopy -s -o -Q -i '" + img + "@@" + Parts(img)[int.Parse(m.Groups[2].Value) - 1][0] + "' * ::"); }
}
