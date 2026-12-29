param([Parameter(Mandatory=$true)][string]$Image,
      [ValidateRange(16,524288)][int]$SizeMiB = $(if ($env:PAVONIS_DATA_MIB) { $env:PAVONIS_DATA_MIB } else { 1024 }))
$ErrorActionPreference = 'Stop'
# First use only. Never open an existing data disk for writing.
if (Test-Path -LiteralPath $Image) { return }
Add-Type -TypeDefinition @'
using System;
using System.IO;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

public static class PavonisData {
    [DllImport("kernel32.dll", SetLastError=true)]
    static extern bool DeviceIoControl(SafeFileHandle h, uint code, IntPtr input, int n,
        IntPtr output, int m, out int returned, IntPtr overlapped);
    const int Block = 4096, Inodes = 8192, Table = Inodes * 128 / Block;
    static void U16(byte[] b, int at, int n) { BitConverter.GetBytes((ushort)n).CopyTo(b, at); }
    static void U32(byte[] b, int at, int n) { BitConverter.GetBytes(n).CopyTo(b, at); }
    static void Put(FileStream file, long block, byte[] bytes) {
        file.Position = block * Block;
        file.Write(bytes, 0, bytes.Length);
    }
    static byte[] Bitmap(int used, int valid) {
        byte[] b = new byte[Block];
        for (int i=0; i<used; i++) b[i/8] |= (byte)(1 << (i%8));
        for (int i=valid; i<Block*8; i++) b[i/8] |= (byte)(1 << (i%8));
        return b;
    }
    static bool Backup(int group) {
        if (group < 2) return true;
        foreach (int p in new int[]{3,5,7}) {
            int n=group;
            while (n%p==0) n/=p;
            if (n==1) return true;
        }
        return false;
    }
    static void Entry(byte[] b, int at, int length, string name) {
        U32(b,at,2); U16(b,at+4,length); b[at+6]=(byte)name.Length; b[at+7]=2;
        System.Text.Encoding.ASCII.GetBytes(name).CopyTo(b,at+8);
    }
    public static void Create(string path, int mib) {
        using (FileStream f = new FileStream(path,FileMode.CreateNew,FileAccess.Write,FileShare.None)) {
            int returned;
            if (!DeviceIoControl(f.SafeFileHandle,0x900c4,IntPtr.Zero,0,IntPtr.Zero,0,out returned,IntPtr.Zero))
                throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
            f.SetLength((long)mib << 20);
            int blocks=mib*256, groups=(blocks+32767)/32768;
            // Even groups prevent a short final group from losing its inode table.
            int span=((blocks+groups-1)/groups+7)&~7;
            int free=blocks, root=0;
            byte[] descriptors=new byte[((groups*32+Block-1)/Block)*Block];
            for (int i=0; i<groups; i++) {
                int start=i*span, size=Math.Min(span,blocks-start);
                int skip=Backup(i) ? 1+descriptors.Length/Block : 0;
                int used=skip+2+Table+(i==0 ? 1 : 0), reserved=i==0 ? 10 : 0;
                if (used>size) throw new InvalidDataException("Short group");
                free-=used;
                int d=i*32, bitmap=start+skip;
                U32(descriptors,d,bitmap); U32(descriptors,d+4,bitmap+1); U32(descriptors,d+8,bitmap+2);
                U16(descriptors,d+12,size-used); U16(descriptors,d+14,Inodes-reserved);
                U16(descriptors,d+16,i==0 ? 1 : 0);
                Put(f,bitmap,Bitmap(used,size)); Put(f,bitmap+1,Bitmap(reserved,Inodes));
                if (i==0) root=used-1;
            }
            byte[] sb=new byte[Block];
            U32(sb,0,groups*Inodes); U32(sb,4,blocks); U32(sb,12,free); U32(sb,16,groups*Inodes-10);
            U32(sb,24,2); U32(sb,28,2); U32(sb,32,span); U32(sb,36,span); U32(sb,40,Inodes);
            U16(sb,54,65535); U16(sb,56,0xef53); U16(sb,58,1); U16(sb,60,1);
            U32(sb,76,1); U32(sb,84,11); U16(sb,88,128);
            U32(sb,96,2); U32(sb,100,3); // filetype, sparse_super, large_file
            Guid.NewGuid().ToByteArray().CopyTo(sb,104);
            System.Text.Encoding.ASCII.GetBytes("PAVO").CopyTo(sb,120);
            for (int i=0; i<groups; i++) if (Backup(i)) {
                U16(sb,90,i);
                if (i==0) { f.Position=1024; f.Write(sb,0,1024); }
                else Put(f,i*span,sb);
                Put(f,i*span+1,descriptors);
            }
            byte[] table=new byte[Block], dir=new byte[Block];
            U16(table,128,0x41ed); U32(table,132,Block); U16(table,154,2);
            U32(table,156,8); U32(table,168,root);
            Put(f,root-Table,table);
            Entry(dir,0,12,"."); Entry(dir,12,Block-12,".."); Put(f,root,dir);
            f.Flush(true);
        }
    }
}
'@
$target = [IO.Path]::GetFullPath($Image)
$temporary = $target + '.' + [Guid]::NewGuid().ToString('N') + '.tmp'
try {
    [PavonisData]::Create($temporary,$SizeMiB)
    [IO.File]::Move($temporary,$target)
} finally {
    if (Test-Path -LiteralPath $temporary) { Remove-Item -LiteralPath $temporary }
}
