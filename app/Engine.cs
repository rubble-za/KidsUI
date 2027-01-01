// The work behind the window: finding cards, reading images and running the jobs. C# 5 syntax and ASCII.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;

public class RawDisk { public int Number; public string Name, Unique, Table; public long Size; public int Sector; public bool ReadOnly; }
public class CardVolume { public string Root, Label; public long Size, Free; }

public abstract class Disks
{
    public abstract string PathOf(int number);
    public abstract List<RawDisk> Raw();
    public abstract List<CardVolume> Volumes(int number, bool assign);
    public abstract void Sync(string root);
    public abstract void Refresh(int number);
    public abstract void Eject(int number);
    public abstract string Tar { get; }
}

class ImageSource : IDisposable
{
    public Stream Data; public long Length; public Process Tool; public List<IDisposable> Also = new List<IDisposable>();
    public void Dispose()
    {
        if (Data != null) Data.Dispose();
        foreach (IDisposable d in Also) d.Dispose();
        if (Tool != null) { try { if (!Tool.HasExited) Tool.Kill(); } catch (InvalidOperationException) { } catch (System.ComponentModel.Win32Exception) { } Tool.Dispose(); }
    }
}

public class CardInfo { public string Id, Mark, Name, Kind; public int Number; public long Size; public bool ReadOnly, Backup; public List<CardVolume> Volumes; }

// Puts bytes that were already read back in front of a stream.
class Joined : Stream
{
    byte[] head; int at; Stream rest;
    public Joined(byte[] h, Stream r) { head = h; rest = r; }
    public override int Read(byte[] b, int o, int n)
    {
        if (at >= head.Length) return rest.Read(b, o, n);
        n = Math.Min(n, head.Length - at); Array.Copy(head, at, b, o, n); at += n; return n;
    }
    protected override void Dispose(bool all) { if (all) rest.Dispose(); base.Dispose(all); }
    public override bool CanRead { get { return true; } } public override bool CanSeek { get { return false; } } public override bool CanWrite { get { return false; } }
    public override long Length { get { throw new NotSupportedException(); } } public override long Position { get { throw new NotSupportedException(); } set { throw new NotSupportedException(); } }
    public override void Flush() { } public override long Seek(long o, SeekOrigin w) { throw new NotSupportedException(); } public override void SetLength(long n) { throw new NotSupportedException(); } public override void Write(byte[] b, int o, int n) { throw new NotSupportedException(); }
}

static class Engine
{
    public static Disks Disk;
    public static volatile string Step = "";
    static TextWriter log = TextWriter.Null;

    public static string LogPath { get { return Path.Combine(Path.GetTempPath(), "kidsui-wizard.log"); } }
    public static void Start(Disks d)
    {
        Disk = d;
        try { log = new StreamWriter(LogPath, false); } catch (IOException) { } catch (UnauthorizedAccessException) { }
        Log("Started, " + BuildInfo.Package);
    }
    public static void Log(string t) { lock (typeof(Engine)) { log.WriteLine(DateTime.Now.ToString("HH:mm:ss ") + t); log.Flush(); } }
    public static Exception Inner(Exception e) { while (e.InnerException != null) e = e.InnerException; return e; }
    static string Hex(byte[] b, int n) { StringBuilder s = new StringBuilder(); for (int i = 0; i < n; i++) s.Append(b[i].ToString("x2")); return s.ToString(); }
    static string ShortHash(string t) { using (SHA256 h = SHA256.Create()) return Hex(h.ComputeHash(Encoding.UTF8.GetBytes(t)), 8); }
    static Stream Resource(string name) { return Assembly.GetExecutingAssembly().GetManifestResourceStream(name); }

    // ---- cards ----
    // The id names the reader slot. The mark describes what is on the card, so a swapped card is noticed.
    static string Id(RawDisk d) { return ShortHash(d.Number + "|" + d.Unique + "|" + d.Size); }
    static string Mark(RawDisk d, List<CardVolume> v) { return ShortHash(d.Table + "|" + string.Join(";", v.Select(x => x.Label + "|" + x.Size + "|" + x.Free))); }

    public static List<CardInfo> Cards()
    {
        List<CardInfo> all = new List<CardInfo>();
        foreach (RawDisk d in Disk.Raw())
        {
            List<CardVolume> vols = Disk.Volumes(d.Number, false);
            string kind = vols.Count == 0 ? "blank" : "other";
            foreach (CardVolume v in vols)
            {
                Func<string, bool> has = n => Directory.Exists(Path.Combine(v.Root, n)) || File.Exists(Path.Combine(v.Root, n));
                if (has("MUOS")) { kind = "muos"; break; }
                if (has("anbernic")) { kind = has("dmenu.bin") ? "anbernic-ready" : "anbernic"; break; }
                if (has(".system") || has("MinUI.zip")) { kind = "kidsui"; break; }
            }
            all.Add(new CardInfo { Id = Id(d), Mark = Mark(d, vols), Number = d.Number, Name = d.Name, Size = d.Size, ReadOnly = d.ReadOnly, Kind = kind, Volumes = vols, Backup = vols.Any(v => HasBackup(v.Root)) });
        }
        return all;
    }

    // The handheld copies saved games to "KidsUI backup" on its system card. In doubt the person is warned.
    static bool HasBackup(string root)
    {
        try
        {
            string all = Path.Combine(root, "KidsUI backup");
            return Directory.Exists(all) && Directory.GetDirectories(all).Any(d => Directory.GetFiles(d, "*.zip").Length > 0);
        }
        catch (Exception e) { Log(e.ToString()); return true; }
    }

    public static RawDisk Find(string id, string mark)
    {
        RawDisk d = Disk.Raw().FirstOrDefault(x => Id(x) == id);
        if (d == null) throw new Exception("That card is no longer connected. Put it back, refresh the list and choose it again.");
        if (d.ReadOnly) throw new Exception("The card is write-protected. Slide the lock switch on the adapter to the other side.");
        if (d.Sector != 512) throw new Exception("This card uses an unusual sector size and is not supported.");
        if (mark != null && Mark(d, Disk.Volumes(d.Number, false)) != mark) throw new Exception("The card was changed or swapped since you chose it. Nothing was erased. Go back and choose it again.");
        return d;
    }

    // ---- jobs ----
    static void Say(string t) { CardWriter.Done = 0; CardWriter.Total = 0; Step = t; Log(t); }

    public static string Job(string a, string id, string mark, string image)
    {
        RawDisk d = Find(id, mark);
        CardVolume v;
        switch (a)
        {
            case "sd1-full":
            case "one-full":
                using (ImageSource s = OpenImage(image))
                {
                    Say("Writing the Anbernic system");
                    try { CardWriter.WriteSystem(s.Data, s.Length, Disk.PathOf(d.Number), d.Size, delegate { Step = "Checking the card"; Log(Step); }); }
                    finally { Log("Image: " + CardWriter.Report); Log("Written: " + CardWriter.Written / 1000000 + " MB"); }
                }
                v = FindSystem(d, 40);
                if (a == "one-full") { if (v == null) return "one-boot-first"; AddAll(v); return "one-done"; }
                if (v == null) return "sd1-boot-first";
                AddStartFile(v); return "sd1-done";
            case "sd1-hook":
            case "one-update":
                v = FindSystem(d, 6);
                if (v == null) throw new Exception("This does not look like an Anbernic system card: there is no \"anbernic\" folder on it. Nothing was changed.");
                if (a == "one-update") { AddAll(v); return "one-done"; }
                AddStartFile(v); return "sd1-done";
            case "sd2-full":
                Say("Formatting the card");
                CardWriter.FormatFat32(Disk.PathOf(d.Number), d.Size, "KIDSUI");
                Say("Copying KidsUI");
                v = WaitFor(d.Number, x => x.Label == "KIDSUI", 40);
                if (v == null) throw new Exception("The card is formatted, but Windows does not show it yet. Take it out, put it back, and choose \"Install or update KidsUI only\".");
                CopyPackage("TF2 card", v.Root, (rel, target) => true); Disk.Sync(v.Root);
                return "sd2-done";
            default:
                Say("Copying KidsUI");
                v = WaitFor(d.Number, x => Directory.Exists(Path.Combine(x.Root, "Roms")) || x.Label == "KIDSUI", 6);
                if (v == null) throw new Exception("There is no Roms folder on this card, so it does not look like a games card. Nothing was changed.");
                if (Directory.Exists(Path.Combine(v.Root, "MUOS"))) throw new Exception("This looks like a muOS card. Nothing was changed.");
                CopyPackage("TF2 card", v.Root, (rel, target) => rel == "MinUI.zip" || !File.Exists(target)); Disk.Sync(v.Root);
                return "sd2-done";
        }
    }

    static CardVolume FindSystem(RawDisk d, int seconds)
    {
        Say("Looking for the games partition");
        return WaitFor(d.Number, x => Directory.Exists(Path.Combine(x.Root, "anbernic")), seconds);
    }
    static void AddStartFile(CardVolume v)
    {
        Say("Adding the KidsUI start file");
        CopyPackage("TF1 card", v.Root, (rel, target) => rel == "dmenu.bin"); Disk.Sync(v.Root);
    }
    // One-card setup: the start file uses the first card when KidsUI is on it. Games and saves are kept.
    static void AddAll(CardVolume v)
    {
        Say("Copying KidsUI");
        CopyPackage("TF2 card", v.Root, (rel, target) => rel == "MinUI.zip" || !File.Exists(target)); AddStartFile(v);
    }

    static CardVolume WaitFor(int number, Func<CardVolume, bool> test, int seconds)
    {
        DateTime end = DateTime.UtcNow.AddSeconds(seconds);
        do
        {
            Disk.Refresh(number);
            CardVolume v = Disk.Volumes(number, true).FirstOrDefault(test);
            if (v != null) return v;
            Thread.Sleep(2000);
        } while (DateTime.UtcNow < end);
        return null;
    }

    // Copies files from the KidsUI package built into this program, and reads each one back.
    static void CopyPackage(string folder, string root, Func<string, string, bool> pick)
    {
        int n = 0;
        using (ZipArchive z = new ZipArchive(Resource("package.zip"), ZipArchiveMode.Read))
            foreach (ZipArchiveEntry e in z.Entries)
            {
                Match m = Regex.Match(e.FullName, "^[^/]+/" + Regex.Escape(folder) + "/(.+)$");
                if (!m.Success) continue;
                string rel = m.Groups[1].Value, target = Path.Combine(root, rel.Replace('/', Path.DirectorySeparatorChar));
                if (rel.EndsWith("/")) { Directory.CreateDirectory(target); continue; }
                if (!pick(rel, target)) continue;
                Directory.CreateDirectory(Path.GetDirectoryName(target));
                using (Stream i = e.Open()) using (FileStream o = File.Create(target)) { i.CopyTo(o, 1 << 20); o.Flush(true); }
                using (Stream i = e.Open()) using (FileStream o = File.OpenRead(target)) using (SHA256 h = SHA256.Create())
                    if (Convert.ToBase64String(h.ComputeHash(i)) != Convert.ToBase64String(h.ComputeHash(o))) throw new Exception("A file did not copy correctly: " + rel);
                n++;
            }
        if (n == 0) throw new Exception("The KidsUI package inside this program is incomplete.");
    }

    static ImageSource OpenImage(string path)
    {
        ImageSource s = new ImageSource();
        try
        {
            string ext = Path.GetExtension(path).ToLowerInvariant();
            if (ext == ".img") { s.Data = File.OpenRead(path); s.Length = s.Data.Length; }
            else if (ext == ".zip")
            {
                ZipArchive z = new ZipArchive(File.OpenRead(path), ZipArchiveMode.Read); s.Also.Add(z);
                ZipArchiveEntry e = z.Entries.Where(x => x.Name.EndsWith(".img", StringComparison.OrdinalIgnoreCase)).OrderByDescending(x => x.Length).FirstOrDefault();
                if (e == null) throw new Exception("There is no .img file inside that zip.");
                s.Data = e.Open(); s.Length = e.Length;
            }
            else if (ext == ".gz") s.Data = new GZipStream(File.OpenRead(path), CompressionMode.Decompress);
            else
            {
                // Unpacked straight onto the card by Windows' own tar, so no space is needed on the PC.
                ProcessStartInfo si = new ProcessStartInfo(Disk.Tar, "-xOf \"" + path + "\" --include \"*.[iI][mM][gG]\"") { UseShellExecute = false, CreateNoWindow = true, RedirectStandardError = true, RedirectStandardOutput = true };
                s.Tool = Process.Start(si);
                s.Tool.ErrorDataReceived += (o, e) => { if (e.Data != null) Log("tar: " + e.Data); }; s.Tool.BeginErrorReadLine();
                byte[] probe = new byte[512]; int got = 0, r;
                while (got < 512 && (r = s.Tool.StandardOutput.BaseStream.Read(probe, got, 512 - got)) > 0) got += r;
                if (got < 512) throw new Exception("Windows could not unpack this file. Right-click it, choose Extract All, and pick the .img file here. The card was not touched.");
                s.Data = new Joined(probe, s.Tool.StandardOutput.BaseStream);
            }
            return s;
        }
        catch { s.Dispose(); throw; }
    }
}
