// Raw card access for KidsUI Wizard: writes the used parts of a system image, grows its games
// partition to fill the card, reads everything back, and formats FAT32. C# 5 syntax and ASCII.
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using Microsoft.Win32.SafeHandles;

public static class CardWriter
{
    public static long Done;      // bytes handled in the current stage, for the progress bar
    public static long Total;     // 0 when unknown
    public static long Written;   // bytes really written to the card
    public static bool Cancel;
    public static string Report = "";   // what the image looked like, for the log
    const int Chunk = 4 * 1024 * 1024;
    const int Sector = 512;

    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern SafeFileHandle CreateFileW(string name, uint access, uint share, IntPtr sec, uint disp, uint flags, IntPtr tmpl);
    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool DeviceIoControl(SafeFileHandle h, uint code, IntPtr inBuf, int inLen, byte[] outBuf, int outLen, out int ret, IntPtr ov);
    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern IntPtr FindFirstVolumeW(StringBuilder name, int len);
    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern bool FindNextVolumeW(IntPtr h, StringBuilder name, int len);
    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool FindVolumeClose(IntPtr h);

    const uint GenericRW = 0xC0000000, ShareRW = 3, OpenExisting = 3, WriteThrough = 0x80000000;
    const uint FsctlLock = 0x00090018, FsctlDismount = 0x00090020;
    const uint IoctlDeviceNumber = 0x002D1080, IoctlUpdateProperties = 0x00070140;

    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool FlushFileBuffers(SafeFileHandle h);
    const uint IoctlEject = 0x002D4808;

    // Makes Windows finish writing files to a drive such as "E:".
    public static void FlushVolume(string drive)
    {
        using (SafeFileHandle h = CreateFileW("\\\\.\\" + drive, GenericRW, ShareRW, IntPtr.Zero, OpenExisting, 0, IntPtr.Zero))
            if (h.IsInvalid || !FlushFileBuffers(h)) throw new IOException("Windows could not finish writing to the card. Try again.");
    }

    public static void Eject(string disk)
    {
        List<SafeFileHandle> held = LockVolumes(disk);
        try { int ret; foreach (SafeFileHandle h in held) DeviceIoControl(h, IoctlEject, IntPtr.Zero, 0, null, 0, out ret, IntPtr.Zero); }
        finally { Release(held); }
    }

    static bool IsDevice(string path) { return path.StartsWith("\\\\.\\"); }

    static FileStream OpenDisk(string path)
    {
        if (!IsDevice(path)) return new FileStream(path, FileMode.Open, FileAccess.ReadWrite, FileShare.ReadWrite); // tests
        SafeFileHandle h = CreateFileW(path, GenericRW, ShareRW, IntPtr.Zero, OpenExisting, WriteThrough, IntPtr.Zero);
        if (h.IsInvalid) throw new IOException("Could not open the card: " + new Win32Exception(Marshal.GetLastWin32Error()).Message);
        return new FileStream(h, FileAccess.ReadWrite, 4096, false);
    }

    // Locks and dismounts every volume on the disk. Keep the handles until writing is finished.
    static List<SafeFileHandle> LockVolumes(string disk)
    {
        List<SafeFileHandle> held = new List<SafeFileHandle>();
        if (!IsDevice(disk)) return held;
        int number = int.Parse(disk.Substring("\\\\.\\PhysicalDrive".Length));
        StringBuilder sb = new StringBuilder(260);
        IntPtr find = FindFirstVolumeW(sb, sb.Capacity);
        if (find == new IntPtr(-1)) throw new IOException("Could not list the volumes on this PC.");
        try
        {
            do
            {
                string vol = sb.ToString().TrimEnd('\\');
                byte[] o = new byte[12]; int ret;
                using (SafeFileHandle q = CreateFileW(vol, 0, ShareRW, IntPtr.Zero, OpenExisting, 0, IntPtr.Zero))
                {
                    if (q.IsInvalid || !DeviceIoControl(q, IoctlDeviceNumber, IntPtr.Zero, 0, o, 12, out ret, IntPtr.Zero)) continue;
                }
                if (BitConverter.ToInt32(o, 0) != 7 || BitConverter.ToInt32(o, 4) != number) continue; // 7 = disk
                SafeFileHandle h = CreateFileW(vol, GenericRW, ShareRW, IntPtr.Zero, OpenExisting, 0, IntPtr.Zero);
                bool ok = false;
                for (int i = 0; i < 20 && !h.IsInvalid && !ok; i++)
                {
                    ok = DeviceIoControl(h, FsctlLock, IntPtr.Zero, 0, null, 0, out ret, IntPtr.Zero);
                    if (!ok) Thread.Sleep(250);
                }
                if (!ok) { h.Dispose(); throw new IOException("Another program is using the card. Close any windows showing its files and try again."); }
                held.Add(h);
                if (!DeviceIoControl(h, FsctlDismount, IntPtr.Zero, 0, null, 0, out ret, IntPtr.Zero))
                    throw new IOException("Windows would not release the card. Take it out, put it back and try again.");
            } while (FindNextVolumeW(find, sb, sb.Capacity));
        }
        catch { Release(held); throw; }
        finally { FindVolumeClose(find); }
        return held;
    }

    static void Release(List<SafeFileHandle> held) { foreach (SafeFileHandle h in held) h.Dispose(); held.Clear(); }

    static void Refresh(FileStream d, string path)
    {
        int ret;
        if (IsDevice(path)) DeviceIoControl(d.SafeFileHandle, IoctlUpdateProperties, IntPtr.Zero, 0, null, 0, out ret, IntPtr.Zero);
    }

    static int Fill(Stream s, byte[] buf, int want)
    {
        int n = 0;
        while (n < want) { int r = s.Read(buf, n, want - n); if (r <= 0) break; n += r; }
        return n;
    }

    static void WriteAt(FileStream d, long pos, byte[] buf, int len)
    {
        d.Seek(pos, SeekOrigin.Begin); d.Write(buf, 0, len);
    }

    static void Zero(FileStream d, long pos, long len)
    {
        byte[] z = new byte[Chunk];
        while (len > 0)
        {
            if (Cancel) throw new OperationCanceledException("Stopped. The card is blank now and has to be prepared again.");
            int n = (int)Math.Min(len, Chunk); WriteAt(d, pos, z, n); pos += n; len -= n; Done += n;
        }
    }

    static uint Get32(byte[] b, int o) { return BitConverter.ToUInt32(b, o); }
    static ulong Get64(byte[] b, int o) { return BitConverter.ToUInt64(b, o); }
    static void Put64(byte[] b, int o, ulong v) { BitConverter.GetBytes(v).CopyTo(b, o); }

    static uint Crc32(byte[] b, int o, int n)
    {
        uint c = 0xFFFFFFFF;
        for (int i = 0; i < n; i++) { c ^= b[o + i]; for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320 & (uint)-(int)(c & 1)); }
        return ~c;
    }

    // The last partition on the image, by position. Offsets point into the first chunk.
    class Table { public bool Gpt; public long Start, End; public int Entry; public int Type; }

    static Table ReadTable(byte[] f, int len)
    {
        Table t = new Table(); StringBuilder r = new StringBuilder();
        int hdr = Sector;
        t.Gpt = Encoding.ASCII.GetString(f, hdr, 8) == "EFI PART";
        if (t.Gpt)
        {
            long at = (long)Get64(f, hdr + 72) * Sector; int count = (int)Get32(f, hdr + 80), size = (int)Get32(f, hdr + 84);
            if (size < 128 || count < 1 || count > 1024 || at < 1024 || at + (long)count * size > len) throw new IOException("The partition table in this image could not be read. Nothing was erased.");
            for (int i = 0; i < count; i++)
            {
                int o = (int)at + i * size; long s = (long)Get64(f, o + 32), e = (long)Get64(f, o + 40);
                if (Get64(f, o) == 0 && Get64(f, o + 8) == 0) continue;
                r.AppendFormat("p{0} start {1} sectors {2} \"{3}\"; ", i + 1, s, e - s + 1, Encoding.Unicode.GetString(f, o + 56, 72).TrimEnd('\0'));
                if (s > t.Start) { t.Start = s; t.End = e + 1; t.Entry = o; }
            }
        }
        else for (int i = 0; i < 4; i++)
        {
            int o = 446 + i * 16; long s = Get32(f, o + 8), n = Get32(f, o + 12);
            if (f[o + 4] == 0 || n == 0) continue;
            r.AppendFormat("p{0} start {1} sectors {2} type {3:X2}; ", i + 1, s, n, f[o + 4]);
            if (s > t.Start) { t.Start = s; t.End = s + n; t.Entry = o; t.Type = f[o + 4]; }
        }
        Report = (t.Gpt ? "GPT: " : "MBR: ") + r;
        if (t.Start == 0) throw new IOException("This file is not a system image for a card. Nothing was erased.");
        return t;
    }

    class Extent { public long At; public int Len; public byte[] Sum; }

    // One run of writing: skips what is already right, remembers what to read back.
    class Job : IDisposable
    {
        public FileStream D; public List<Extent> List = new List<Extent>(); public long ToCheck;
        SHA256 sha = SHA256.Create(); byte[] old = new byte[Chunk];
        public void Dispose() { sha.Dispose(); }

        // Data that must be on the card. Empty stretches are only written if the card holds something else there.
        public void Put(long pos, byte[] b, int off, int n)
        {
            if (Cancel) throw new OperationCanceledException("Stopped. The card is blank now and has to be prepared again.");
            const int piece = 256 * 1024;
            int i = 0;
            while (i < n)
            {
                int start = i; bool empty = Blank(b, off + i, Math.Min(piece, n - i));
                while (i < n && Blank(b, off + i, Math.Min(piece, n - i)) == empty) i += Math.Min(piece, n - i);
                int len = i - start;
                if (empty)
                {
                    D.Seek(pos + start, SeekOrigin.Begin);
                    if (Fill(D, old, len) == len && Blank(old, 0, len)) continue;
                }
                D.Seek(pos + start, SeekOrigin.Begin); D.Write(b, off + start, len); Written += len;
                List.Add(new Extent { At = pos + start, Len = len, Sum = sha.ComputeHash(b, off + start, len) }); ToCheck += len;
            }
        }

        public void Check()
        {
            Done = 0; Total = ToCheck;
            foreach (Extent e in List)
            {
                if (Cancel) throw new OperationCanceledException("Stopped during the check. The card was written but not fully checked.");
                D.Seek(e.At, SeekOrigin.Begin);
                if (Fill(D, old, e.Len) != e.Len) throw new IOException("The card could not be read back. Try another card or reader.");
                byte[] got = sha.ComputeHash(old, 0, e.Len);
                for (int i = 0; i < got.Length; i++) if (got[i] != e.Sum[i])
                    throw new IOException("The card does not hold what was written to it. It may be faulty or fake. Use another card.");
                Done += e.Len;
            }
        }
    }

    static bool Blank(byte[] b, int o, int n)
    {
        int end = o + n;
        for (; o < end && (o & 7) != 0; o++) if (b[o] != 0) return false;
        for (; o + 8 <= end; o += 8) if (BitConverter.ToInt64(b, o) != 0) return false;
        for (; o < end; o++) if (b[o] != 0) return false;
        return true;
    }

    static void Need(Stream s, byte[] b, int n)
    {
        if (Fill(s, b, n) != n) throw new IOException("The image file ended too early. Download it again.");
    }

    // Writes a system image. Only used data is written. If the last partition is FAT32 it is stretched to
    // the end of the card. Returns true if it was. srcLen may be 0 when unknown.
    public static bool WriteSystem(Stream src, long srcLen, string disk, long diskSize, Action stage)
    {
        Done = 0; Written = 0; Total = 0; Report = "";
        if (Cancel) throw new OperationCanceledException("Stopped. The card was not touched.");
        byte[] first = new byte[Chunk], buf = new byte[Chunk];
        if (Fill(src, first, Chunk) < Chunk || first[510] != 0x55 || first[511] != 0xAA)
            throw new IOException("This file is not a system image for a card. Nothing was erased.");
        Table t = ReadTable(first, Chunk);
        long disks = diskSize / Sector, part = t.Start * Sector;
        if (t.End > disks || srcLen > diskSize) throw new IOException("The card is too small for this system image. Nothing was erased.");
        if (srcLen > 0 && srcLen < part) throw new IOException("The image file is incomplete. Download it again. Nothing was erased.");
        Total = t.End * Sector;
        bool special = part >= Chunk;   // otherwise the last partition starts inside the first chunk: copy it plainly
        bool grown = false;
        List<SafeFileHandle> held = LockVolumes(disk);
        try
        {
            using (FileStream d = OpenDisk(disk)) using (Job job = new Job { D = d })
            {
                WriteAt(d, 0, new byte[Chunk], Chunk);      // an interrupted card must look blank, not half right
                WriteAt(d, disks * Sector - 1048576, new byte[1048576], 1048576);   // old backup table
                long pos = Chunk; Done = pos;
                while (special && pos < part)
                {
                    int n = (int)Math.Min(Chunk, part - pos); Need(src, buf, n); job.Put(pos, buf, 0, n); pos += n; Done = pos;
                }
                byte[] boot = new byte[Sector];
                if (special) Need(src, boot, Sector);
                int spc = boot[13], fats = boot[16]; uint res = BitConverter.ToUInt16(boot, 14), fat = Get32(boot, 36), total = Get32(boot, 32);
                bool fat32 = special && boot[510] == 0x55 && boot[511] == 0xAA && BitConverter.ToUInt16(boot, 11) == Sector && spc > 0 && (spc & (spc - 1)) == 0
                    && spc <= 128 && res >= 1 && (fats == 1 || fats == 2) && fat > 0 && BitConverter.ToUInt16(boot, 22) == 0 && BitConverter.ToUInt16(boot, 17) == 0
                    && total > 0 && total <= t.End - t.Start && (t.Gpt || t.Type == 0x0B || t.Type == 0x0C);
                if (fat32)
                {
                    grown = CopyFat(src, job, boot, t, disks, first);
                }
                else
                {
                    Report += "last partition is not FAT32, copied as it is";
                    if (special) Need(src, buf, Chunk - Sector < t.End * Sector - pos - Sector ? Chunk - Sector : (int)(t.End * Sector - pos - Sector));
                    if (special)
                    {
                        int n = (int)Math.Min(Chunk, t.End * Sector - pos); byte[] join = new byte[n];
                        boot.CopyTo(join, 0); Array.Copy(buf, 0, join, Sector, n - Sector); job.Put(pos, join, 0, n); pos += n; Done = pos;
                    }
                    while (true)   // to the end of the file, which also covers a backup table
                    {
                        int n = Fill(src, buf, Chunk); if (n == 0) break;
                        int padded = (n + Sector - 1) / Sector * Sector; Array.Clear(buf, n, padded - n);
                        if (pos + padded > diskSize) throw new IOException("The card is too small for this system image.");
                        job.Put(pos, buf, 0, padded); pos += padded; Done = Math.Min(pos, Total); if (n < Chunk) break;
                    }
                    if (pos < t.End * Sector) throw new IOException("The image file ended too early. Download it again.");
                }
                job.Put(0, first, 0, Chunk);   // partition table goes last
                d.Flush(true);
                stage(); job.Check();
                Release(held);
                Refresh(d, disk);
            }
        }
        finally { Release(held); }
        return grown;
    }

    // Copies a FAT32 partition by its own list of used clusters, into the same partition made larger.
    // Cluster numbers and cluster size stay the same, so files need no other change.
    static bool CopyFat(Stream src, Job job, byte[] boot, Table t, long disks, byte[] first)
    {
        uint spc = boot[13], fats = boot[16], res = BitConverter.ToUInt16(boot, 14), fat = Get32(boot, 36), total = Get32(boot, 32);
        uint clusters = (uint)((total - res - (long)fats * fat) / spc);
        if ((long)fat * Sector < ((long)clusters + 2) * 4) throw new IOException("The games partition in this image is damaged. Download it again.");
        byte[] head = new byte[res * Sector]; boot.CopyTo(head, 0);
        byte[] rest = new byte[(res - 1) * Sector]; Need(src, rest, rest.Length); rest.CopyTo(head, Sector);
        byte[] map = new byte[(int)(((long)clusters + 2) * 4)];
        byte[] buf = new byte[Chunk];
        for (uint c = 0; c < fats; c++)
            for (long o = 0; o < (long)fat * Sector; )
            {
                int n = (int)Math.Min(Chunk, (long)fat * Sector - o); Need(src, buf, n);
                if (c == 0 && o < map.Length) Array.Copy(buf, 0, map, (int)o, (int)Math.Min(n, map.Length - o));
                o += n;
            }
        uint used = 0, top = 1;
        for (uint i = 2; i < clusters + 2; i++) if ((Get32(map, (int)i * 4) & 0x0FFFFFFF) != 0) { used++; top = i; }

        // new size
        long end = t.Gpt ? (disks - 34) / 2048 * 2048 : disks;
        long room = Math.Min(Math.Min(end - t.Start, 0xFFFFFFFFL), 0x0FFFFF00L * spc);
        uint nres = res, nfat = fat, ntotal = total; bool grow = room > t.End - t.Start;
        if (grow)
        {
            ntotal = (uint)room;
            nfat = (uint)((((ntotal - res) / spc + 2) * 4L + Sector - 1) / Sector);
            nres = res + (uint)((2048 - (t.Start + res + (long)fats * nfat) % 2048) % 2048);   // data starts on a 1 MB boundary
            if (nres > 65535) nres = res;
        }
        uint nclusters = (uint)((ntotal - nres - (long)fats * nfat) / spc);
        Report += string.Format("games partition: {0} KB clusters, {1} MB used, {2} MB before, {3} MB now", spc / 2, (long)used * spc / 2048, total / 2048, ntotal / 2048);

        int copy = BitConverter.ToUInt16(head, 50), info = BitConverter.ToUInt16(head, 48);
        foreach (int at in new int[] { 0, copy })
        {
            int o = at * Sector;
            if ((at == 0 || (copy > 0 && copy < res)) && head[o + 510] == 0x55 && head[o + 511] == 0xAA)
            { Put16(head, o + 14, (int)nres); Put32(head, o + 32, ntotal); Put32(head, o + 36, nfat); }
            int f = (at + info) * Sector;
            if (info > 0 && at + info < res && Get32(head, f) == 0x41615252) { Put32(head, f + 488, nclusters - used); Put32(head, f + 492, top + 1 < nclusters + 2 ? top + 1 : 2); }
        }
        long p = t.Start * Sector, data = p + ((long)nres + (long)fats * nfat) * Sector;
        long bulk = (long)(top - 1) * spc * Sector;
        Total = p + bulk; Done = p;
        byte[] front = new byte[nres * Sector]; head.CopyTo(front, 0);
        for (int o = 0; o < front.Length; o += Chunk) job.Put(p + o, front, o, Math.Min(Chunk, front.Length - o));
        for (uint c = 0; c < fats; c++)
            for (long o = 0; o < (long)nfat * Sector; )
            {
                int n = (int)Math.Min(Chunk, (long)nfat * Sector - o); Array.Clear(buf, 0, n);
                if (o < map.Length) Array.Copy(map, (int)o, buf, 0, (int)Math.Min(n, map.Length - o));
                job.Put(p + ((long)nres + (long)c * nfat) * Sector + o, buf, 0, n); o += n;
            }
        int size = (int)spc * Sector, per = Chunk / size;
        for (uint i = 2; i <= top; )
        {
            int k = (int)Math.Min(per, top - i + 1); Need(src, buf, k * size);
            for (int j = 0; j < k; )
            {
                int from = j; uint v = Get32(map, (int)(i + j) * 4) & 0x0FFFFFFF;
                if (v == 0 || v == 0x0FFFFFF7) { j++; continue; }
                while (j < k && (v = Get32(map, (int)(i + j) * 4) & 0x0FFFFFFF) != 0 && v != 0x0FFFFFF7) j++;
                job.Put(data + (long)(i + from - 2) * size, buf, from * size, (j - from) * size);
            }
            i += (uint)k; Done += (long)k * size;
            if (Cancel) throw new OperationCanceledException("Stopped. The card is blank now and has to be prepared again.");
        }

        if (!t.Gpt) { if (grow) Put32(first, t.Entry + 12, ntotal); return grow; }
        // GPT keeps a second copy at the end of the card, so it is always rebuilt for this card
        int h = Sector, hs = (int)Get32(first, h + 12), cnt = (int)Get32(first, h + 80), es = (int)Get32(first, h + 84), et = (int)Get64(first, h + 72) * Sector;
        if (grow) Put64(first, t.Entry + 40, (ulong)(t.Start + ntotal - 1));
        int tableLen = cnt * es, tableSec = (tableLen + Sector - 1) / Sector;
        if (tableSec > 32 || hs < 92 || hs > Sector) throw new IOException("This image has an unusual partition table. The card is blank now.");
        Put64(first, h + 32, (ulong)(disks - 1)); Put64(first, h + 48, (ulong)(disks - 34));
        Put32(first, h + 88, Crc32(first, et, tableLen)); Put32(first, h + 16, 0); Put32(first, h + 16, Crc32(first, h, hs));
        byte[] back = new byte[33 * Sector]; Array.Copy(first, et, back, 0, tableLen);
        int bh = 32 * Sector; Array.Copy(first, h, back, bh, hs);
        Put64(back, bh + 24, (ulong)(disks - 1)); Put64(back, bh + 32, 1); Put64(back, bh + 72, (ulong)(disks - 33));
        Put32(back, bh + 16, 0); Put32(back, bh + 16, Crc32(back, bh, hs));
        job.Put((disks - 33) * Sector, back, 0, back.Length);
        for (int i = 0; i < 4; i++) if (first[446 + i * 16 + 4] == 0xEE) Put32(first, 446 + i * 16 + 12, (uint)Math.Min(disks - Get32(first, 446 + i * 16 + 8), 0xFFFFFFFFL));
        return grow;
    }

    static void Put16(byte[] b, int o, int v) { b[o] = (byte)v; b[o + 1] = (byte)(v >> 8); }
    static void Put32(byte[] b, int o, uint v) { b[o] = (byte)v; b[o + 1] = (byte)(v >> 8); b[o + 2] = (byte)(v >> 16); b[o + 3] = (byte)(v >> 24); }

    // One FAT32 partition with an MBR, any size up to 2 TB. Windows' own tools can refuse above 32 GB.
    public static void FormatFat32(string disk, long diskSize, string label)
    {
        Done = 0;
        if (Cancel) throw new OperationCanceledException("Stopped. The card was not touched.");
        const uint start = 8192, reservedMin = 32;
        long sectors = diskSize / Sector;
        if (sectors < 1048576) throw new IOException("The card is too small.");
        if (sectors > 0xFFFFFFFFL) throw new IOException("Cards over 2 TB are not supported.");
        uint total = (uint)(sectors - start);
        long gb = diskSize / 1000000000L;
        uint spc = gb <= 8 ? 8u : gb <= 16 ? 16u : gb <= 32 ? 32u : 64u;
        uint reserved = reservedMin, fat = 0;
        fat = (uint)(((long)total - reserved + (256L * spc + 2) / 2 - 1) / ((256L * spc + 2) / 2));
        uint misaligned = (reserved + 2 * fat) % spc;
        if (misaligned != 0) reserved += spc - misaligned;   // clusters line up with the card's blocks
        uint clusters = (total - reserved - 2 * fat) / spc;
        byte[] lab = Encoding.ASCII.GetBytes(label.ToUpperInvariant().PadRight(11).Substring(0, 11));

        byte[] bs = new byte[Sector];
        bs[0] = 0xEB; bs[1] = 0x58; bs[2] = 0x90;
        Encoding.ASCII.GetBytes("MSWIN4.1").CopyTo(bs, 3);
        Put16(bs, 11, Sector); bs[13] = (byte)spc; Put16(bs, 14, (int)reserved); bs[16] = 2;
        bs[21] = 0xF8; Put16(bs, 24, 63); Put16(bs, 26, 255); Put32(bs, 28, start); Put32(bs, 32, total);
        Put32(bs, 36, fat); Put32(bs, 44, 2); Put16(bs, 48, 1); Put16(bs, 50, 6);
        bs[64] = 0x80; bs[66] = 0x29; Put32(bs, 67, (uint)DateTime.Now.Ticks); lab.CopyTo(bs, 71);
        Encoding.ASCII.GetBytes("FAT32   ").CopyTo(bs, 82); bs[510] = 0x55; bs[511] = 0xAA;
        byte[] info = new byte[Sector];
        Put32(info, 0, 0x41615252); Put32(info, 484, 0x61417272); Put32(info, 488, clusters - 1); Put32(info, 492, 3);
        info[510] = 0x55; info[511] = 0xAA;
        byte[] third = new byte[Sector]; third[510] = 0x55; third[511] = 0xAA;
        byte[] f = new byte[Sector]; Put32(f, 0, 0x0FFFFFF8); Put32(f, 4, 0x0FFFFFFF); Put32(f, 8, 0x0FFFFFFF);
        byte[] root = new byte[Sector]; lab.CopyTo(root, 0); root[11] = 0x08;
        byte[] mbr = new byte[Sector];
        Put32(mbr, 440, (uint)DateTime.Now.Ticks ^ 0x4B494453);
        mbr[446 + 1] = 0xFE; mbr[446 + 2] = 0xFF; mbr[446 + 3] = 0xFF; mbr[446 + 4] = 0x0C;
        mbr[446 + 5] = 0xFE; mbr[446 + 6] = 0xFF; mbr[446 + 7] = 0xFF;
        Put32(mbr, 446 + 8, start); Put32(mbr, 446 + 12, total); mbr[510] = 0x55; mbr[511] = 0xAA;

        List<SafeFileHandle> held = LockVolumes(disk);
        try
        {
            using (FileStream d = OpenDisk(disk))
            {
                long p = (long)start * Sector, head = ((long)reserved + 2L * fat + spc) * Sector, tail = 1024 * 1024;
                Total = p + head + tail;
                Zero(d, 0, p);                                          // old partition table and boot code
                Zero(d, sectors * Sector - tail, tail);                 // old backup table
                Zero(d, p, head);
                long fatAt = p + (long)reserved * Sector;
                WriteAt(d, fatAt, f, Sector); WriteAt(d, fatAt + (long)fat * Sector, f, Sector);
                WriteAt(d, p + ((long)reserved + 2L * fat) * Sector, root, Sector);
                foreach (int copy in new int[] { 0, 6 })
                {
                    WriteAt(d, p + (copy + 1) * Sector, info, Sector);
                    WriteAt(d, p + (copy + 2) * Sector, third, Sector);
                    WriteAt(d, p + copy * Sector, bs, Sector);
                }
                WriteAt(d, 0, mbr, Sector);
                d.Flush(true);
                Release(held);
                Refresh(d, disk);
            }
        }
        finally { Release(held); }
    }
}
