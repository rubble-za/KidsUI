// Finds SD cards through Windows' own storage interface. Only removable media is ever returned.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Management;

static class Backend
{
    public static Disks Create() { return new WindowsDisks(); }
    public static string PickFile(System.Windows.Forms.IWin32Window owner)
    {
        using (System.Windows.Forms.OpenFileDialog d = new System.Windows.Forms.OpenFileDialog { Title = "Choose the Anbernic system file", Filter = "System file|*.img;*.zip;*.7z;*.gz;*.xz;*.rar" })
            return d.ShowDialog(owner) == System.Windows.Forms.DialogResult.OK ? d.FileName : null;
    }
    public static void Ready(System.Windows.Forms.Form window) { }

    [System.Runtime.InteropServices.DllImport("kernel32.dll")]
    static extern uint SetThreadExecutionState(uint flags);
    public static void StayAwake(bool on) { SetThreadExecutionState(on ? 0x80000001 : 0x80000000); }   // no sleep while a card is written
}

class WindowsDisks : Disks
{
    const string Storage = @"root\Microsoft\Windows\Storage";
    static List<ManagementObject> Query(string scope, string q)
    {
        using (ManagementObjectSearcher s = new ManagementObjectSearcher(scope, q)) return s.Get().Cast<ManagementObject>().ToList();
    }
    static string S(ManagementObject o, string p) { object v = o[p]; return v == null ? "" : v.ToString().Trim(); }

    public override string PathOf(int number) { return @"\\.\PhysicalDrive" + number; }
    public override string Tar { get { return Path.Combine(Environment.SystemDirectory, "tar.exe"); } }
    public override void Sync(string root) { CardWriter.FlushVolume(root.Substring(0, 2)); }
    public override void Eject(int number) { CardWriter.Eject(PathOf(number)); }

    public override List<RawDisk> Raw()
    {
        List<RawDisk> all = new List<RawDisk>();
        Dictionary<int, ManagementObject> info = Query(Storage, "SELECT * FROM MSFT_Disk").ToDictionary(x => Convert.ToInt32(x["Number"]));
        foreach (ManagementObject w in Query(@"root\cimv2", "SELECT Index, MediaType, PNPDeviceID, SerialNumber FROM Win32_DiskDrive"))
        {
            ManagementObject d;
            if (!info.TryGetValue(Convert.ToInt32(w["Index"]), out d)) continue;
            // Leave out anything Windows runs from, and leave out a disk if Windows does not say.
            if (d["IsBoot"] == null || d["IsSystem"] == null || (bool)d["IsBoot"] || (bool)d["IsSystem"]) continue;
            if (S(w, "MediaType") != "Removable Media" && Convert.ToInt32(d["BusType"] ?? 0) != 12) continue;   // 12 = SD
            long size = Convert.ToInt64(d["Size"] ?? 0);
            if (size < 1L << 30) continue;   // empty reader slots report 0
            all.Add(new RawDisk { Number = Convert.ToInt32(w["Index"]), Name = S(d, "FriendlyName"), Size = size, Unique = S(w, "PNPDeviceID") + "|" + S(w, "SerialNumber"),
                Table = S(d, "PartitionStyle") + "|" + S(d, "Signature") + "|" + S(d, "Guid"), Sector = Convert.ToInt32(d["LogicalSectorSize"] ?? 0), ReadOnly = d["IsReadOnly"] != null && (bool)d["IsReadOnly"] });
        }
        return all;
    }

    static List<ManagementObject> Partitions(int number) { return Query(Storage, "SELECT * FROM MSFT_Partition WHERE DiskNumber = " + number); }
    static int Letter(ManagementObject p) { return p["DriveLetter"] == null ? 0 : Convert.ToInt32(p["DriveLetter"]); }

    public override List<CardVolume> Volumes(int number, bool assign)
    {
        if (assign)
            foreach (ManagementObject p in Partitions(number).Where(x => Letter(x) == 0 && Readable(x)))
                try
                {
                    ManagementBaseObject a = p.GetMethodParameters("AddAccessPath"); a["AssignDriveLetter"] = true;
                    p.InvokeMethod("AddAccessPath", a, null);
                }
                catch (ManagementException) { }
        List<CardVolume> all = new List<CardVolume>();
        foreach (ManagementObject p in Partitions(number).Where(x => Letter(x) != 0))
        {
            DriveInfo i = new DriveInfo(((char)Letter(p)).ToString());
            try { if (i.IsReady) all.Add(new CardVolume { Root = i.Name, Label = i.VolumeLabel ?? "", Size = i.TotalSize, Free = i.TotalFreeSpace }); }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
        }
        return all;
    }

    // FAT, FAT32, exFAT and NTFS partition types. Linux partitions get no drive letter.
    static bool Readable(ManagementObject p)
    {
        int mbr = Convert.ToInt32(p["MbrType"] ?? 0);
        return mbr == 6 || mbr == 7 || mbr == 11 || mbr == 12 || mbr == 14 || S(p, "GptType").ToLowerInvariant() == "{ebd0a0a2-b9e5-4433-87c0-68b6b72699c7}";
    }

    public override void Refresh(int number)
    {
        try { foreach (ManagementObject d in Query(Storage, "SELECT * FROM MSFT_Disk WHERE Number = " + number)) d.InvokeMethod("Refresh", null, null); }
        catch (ManagementException) { }
        try { using (ManagementClass c = new ManagementClass(Storage, "MSFT_StorageSetting", null)) c.InvokeMethod("UpdateHostStorageCache", null, null); }
        catch (ManagementException) { }
    }
}
