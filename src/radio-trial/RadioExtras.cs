// SPDX-License-Identifier: GPL-3.0-or-later
// RadioExtras.cs  --  the control block (HUD, volume, seek, repeat, shuffle), the update check and the drop-in logo.
using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.IO;
using System.IO.Compression;
using System.IO.MemoryMappedFiles;
using System.Net;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;

// "Local\TheBigRadVIo-Control-<pid>", created by the plugin. Layout: src/spatial-radio/ControlBridge.h.
internal sealed unsafe class ControlLink : IDisposable {
    internal const int Commands=8, VolumeSteps=12, SeekSeconds=16, StockVolume=20, Sources=24, Source=28, VolumePercent=32,
        Repeat=36, Shuffle=40, HudSerial=44, LastAction=48, UpdateSerial=52, UpdateTag=56, Wheel=96;
    internal const int RepeatToggle=1, ShuffleToggle=2;
    internal const int ActionSeekForward=6, ActionSeekBack=7, ActionRepeat=8, ActionShuffle=9, ActionVolumeUp=4, ActionVolumeDown=5;
    const uint Magic=0x31435253;

    MemoryMappedFile map;
    MemoryMappedViewAccessor view;
    byte* pointer;

    internal static ControlLink Open(int pid) {
        MemoryMappedFile map=null;
        MemoryMappedViewAccessor view=null;
        try {
            map=MemoryMappedFile.OpenExisting(@"Local\TheBigRadVIo-Control-"+pid,MemoryMappedFileRights.ReadWrite);
            view=map.CreateViewAccessor(0,112,MemoryMappedFileAccess.ReadWrite);
            if(view.ReadUInt32(0)!=Magic) { view.Dispose(); map.Dispose(); return null; }
            var link=new ControlLink {map=map,view=view};
            byte* start=null;
            view.SafeMemoryMappedViewHandle.AcquirePointer(ref start);
            link.pointer=start+view.PointerOffset;
            return link;
        } catch(IOException) {}
          catch(UnauthorizedAccessException) {}
        if(view!=null)view.Dispose();
        if(map!=null)map.Dispose();
        return null;
    }

    int* At(int offset) { return (int*)(pointer+offset); }
    internal int Read(int offset) { return Volatile.Read(ref *At(offset)); }
    internal int Take(int offset) { return Interlocked.Exchange(ref *At(offset),0); }
    internal void Write(int offset,int value) { Interlocked.Exchange(ref *At(offset),value); }
    internal void Announce(int action) { Write(LastAction,action); Interlocked.Increment(ref *At(HudSerial)); }

    internal void ReportUpdate(string tag) {
        var raw=new byte[40];
        var bytes=Encoding.UTF8.GetBytes(tag);
        Array.Copy(bytes,raw,Math.Min(bytes.Length,39));
        view.WriteArray(UpdateTag,raw,0,raw.Length);
        Thread.MemoryBarrier();
        Interlocked.Increment(ref *At(UpdateSerial));
    }

    public void Dispose() {
        if(pointer!=null) { view.SafeMemoryMappedViewHandle.ReleasePointer(); pointer=null; }
        view.Dispose();
        map.Dispose();
    }
}

// Checks GitHub at most once a day for a newer release of this fork. Sends no user data: only a generic client name.
internal static class UpdateCheck {
    internal const string Version=Brand.Version;
    const string Releases="https://api.github.com/repos/SixEyedVixen/TheBigRadVIo-Mod/releases?per_page=10";
    static readonly Regex TagPattern=new Regex(@"^v?(\d+)\.(\d+)\.(\d+)(?:-ytmrs\.(\d+))?$");

    // Major, minor, patch, build; null for tags of other channels.
    internal static int[] Parse(string tag) {
        var match=TagPattern.Match(tag??"");
        if(!match.Success)return null;
        return new[]{Int32.Parse(match.Groups[1].Value),Int32.Parse(match.Groups[2].Value),Int32.Parse(match.Groups[3].Value),
            match.Groups[4].Success ? Int32.Parse(match.Groups[4].Value) : 0};
    }

    internal static bool Newer(string candidate,string current) {
        var a=Parse(candidate);
        var b=Parse(current);
        if(a==null||b==null)return false;
        for(int i=0;i<a.Length;++i) if(a[i]!=b[i]) return a[i]>b[i];
        return false;
    }

    // The newest tag among the returned releases, or null.
    internal static string Newest(string json) {
        string best=null;
        foreach(Match match in Regex.Matches(json??"",@"""tag_name""\s*:\s*""([^""]{1,40})"""))
            if(Parse(match.Groups[1].Value)!=null && (best==null||Newer(match.Groups[1].Value,best))) best=match.Groups[1].Value;
        return best;
    }

    internal static void Run(string folder,Func<ControlLink> control,Action<string> note,WaitHandle stop) {
        try {
            if(Option(folder,"Updates","Check","1")=="0")return;
            var state=Path.Combine(folder,"TheBigRadVIoUpdate.txt");
            string newest=null;
            long checkedAt=0;
            try {
                var lines=File.ReadAllLines(state);
                if(lines.Length>=2) { Int64.TryParse(lines[0],out checkedAt); newest=lines[1]; }
            } catch(IOException) {}
              catch(UnauthorizedAccessException) {}
            if(DateTime.UtcNow.Ticks-checkedAt>TimeSpan.TicksPerDay || checkedAt>DateTime.UtcNow.Ticks) {
                ServicePointManager.SecurityProtocol|=(SecurityProtocolType)3072; // TLS 1.2
                var request=(HttpWebRequest)WebRequest.Create(Releases);
                request.UserAgent="TheBigRadVIo-Mod-update-check";
                request.Accept="application/vnd.github+json";
                request.Timeout=8000;
                request.ReadWriteTimeout=8000;
                using(var response=request.GetResponse())
                using(var reader=new StreamReader(response.GetResponseStream(),Encoding.UTF8))
                    newest=Newest(reader.ReadToEnd());
                try { File.WriteAllLines(state,new[]{DateTime.UtcNow.Ticks.ToString(),newest??""}); }
                catch(IOException) {}
                catch(UnauthorizedAccessException) {}
            }
            if(newest==null||!Newer(newest,Version)) { note("Update check: "+Version+" is current."); return; }
            note("Update check: "+newest+" is available.");
            // The control block may appear a little after this helper starts.
            for(int i=0;i<60;++i) {
                var link=control();
                if(link!=null) { link.ReportUpdate(newest); return; }
                if(stop.WaitOne(1000))return;
            }
        } catch(WebException e) { note("Update check failed: "+e.Status); }
          catch(Exception e) { note("Update check failed: "+e.GetBaseException().GetType().Name); }
    }

    [System.Runtime.InteropServices.DllImport("kernel32.dll",CharSet=System.Runtime.InteropServices.CharSet.Unicode)]
    static extern uint GetPrivateProfileString(string section,string key,string fallback,StringBuilder value,uint size,string path);

    internal static string Option(string folder,string section,string key,string fallback) {
        var value=new StringBuilder(1024);
        GetPrivateProfileString(section,key,fallback,value,(uint)value.Capacity,Path.Combine(folder,"TheBigRadVIo.ini"));
        return value.ToString();
    }
}

// A square logo.png next to TheBigRadVIo.ini replaces the station artwork. The game holds the UI archive open while
// it runs, so the new artwork is written after the game exits and shows on the next launch.
// The texture format and archive layout follow tools/prepare-wktt-logo.mjs.
internal static class LogoPatch {
    const int Width=256, TileSize=32768;
    const long WkttOffset=169357312;
    const string Resource="data/ttdb/ui/ttdb_ui.ttpf";

    // The archive and the manifests cannot change in one step, so the new hash is noted in the game folder first.
    // Install.mjs reads the same file (finishPendingLogo).
    const string PendingName="TheBigRadVIo-logo-pending.json";
    static readonly Regex RecordedHash=new Regex("(\""+Regex.Escape(Resource)+"\"\\s*:\\s*\")([a-f0-9]{64})\"");

    internal static void ApplyIfChanged(string folder,Action<string> note) {
        var logo=Path.Combine(folder,"logo.png");
        var marker=Path.Combine(folder,"TheBigRadVIoLogo.txt");
        string temporary=null;
        try {
            var manifest=FindManifest(folder);
            string game=manifest==null ? null : GameFolder(manifest);
            if(game!=null)FinishPending(game,manifest,note);
            if(!File.Exists(logo))return;
            if(game==null) { note("Logo: no TheBigRadVIo installation manifest found; run the installer once."); return; }
            var archive=Path.Combine(game,Resource.Replace('/','\\'));
            if(!File.Exists(archive)) { note("Logo: the game's UI archive was not found."); return; }
            // The marker names the logo and the archive it produced, so artwork replaced by the installer is noticed.
            string logoHash=Hash(logo);
            var applied=File.Exists(marker) ? File.ReadAllText(marker).Trim().Split(' ') : new string[0];
            bool sameLogo=applied.Length==3 && applied[0]==logoHash;
            if(sameLogo && applied[2]==Stamp(archive))return;
            string before=Hash(archive);
            if(sameLogo && applied[1]==before) { File.WriteAllText(marker,logoHash+" "+before+" "+Stamp(archive)); return; }
            var shared=Path.Combine(game,"TheBigRadVIo-game.json");
            // The shared record wins: another runner may have changed the artwork since this one was installed.
            if(Recorded(File.Exists(shared) ? shared : manifest)!=before) {
                note("Logo: the game's UI archive does not match the installation; run the installer first.");
                return;
            }
            byte[] pixels=Encode(LoadRgb(logo));
            temporary=archive+".thebigradvio-logo";
            Rewrite(archive,temporary,pixels);
            string after=Hash(temporary);
            if(after!=before) {
                WriteFile(Path.Combine(game,PendingName),"{\"before\":\""+before+"\",\"after\":\""+after+"\"}\n");
                File.Replace(temporary,archive,null);
                temporary=null;
                FinishPending(game,manifest,note);
            }
            File.WriteAllText(marker,logoHash+" "+after+" "+Stamp(archive));
            note("Logo: applied logo.png; it shows from the next launch.");
        } catch(Exception e) {
            note("Logo: not applied ("+e.GetBaseException().Message+").");
        } finally {
            if(temporary!=null) { try { File.Delete(temporary); } catch(IOException) {} catch(UnauthorizedAccessException) {} }
        }
    }

    // Completes a logo change that was interrupted between the archive and the manifests.
    internal static void FinishInterrupted(string folder,Action<string> note) {
        try {
            var manifest=FindManifest(folder);
            string game=manifest==null ? null : GameFolder(manifest);
            if(game!=null)FinishPending(game,manifest,note);
        } catch(Exception e) { note("Logo: could not finish the previous change ("+e.GetBaseException().Message+")."); }
    }

    static void FinishPending(string game,string manifest,Action<string> note) {
        var pending=Path.Combine(game,PendingName);
        if(!File.Exists(pending))return;
        var hashes=Regex.Matches(File.ReadAllText(pending),"[a-f0-9]{64}");
        if(hashes.Count==2) {
            string before=hashes[0].Value, after=hashes[1].Value;
            if(Hash(Path.Combine(game,Resource.Replace('/','\\')))==after)
                foreach(var file in new[]{Path.Combine(game,"TheBigRadVIo-game.json"),manifest}) {
                    if(!File.Exists(file))continue;
                    var text=File.ReadAllText(file);
                    // The runner's own record can be older than the shared one, which is the one setup trusts.
                    if(file!=manifest && Recorded(file)!=before)continue;
                    var updated=RecordedHash.Replace(text,"${1}"+after+"\"");
                    if(updated!=text)WriteFile(file,updated);
                }
        }
        File.Delete(pending);
    }

    static string Recorded(string manifest) {
        var match=RecordedHash.Match(File.ReadAllText(manifest));
        return match.Success ? match.Groups[2].Value : null;
    }

    static string GameFolder(string manifest) {
        var match=Regex.Match(File.ReadAllText(manifest),@"""game""\s*:\s*""((?:[^""\\]|\\.)*)""");
        return match.Success ? Regex.Unescape(match.Groups[1].Value) : null;
    }

    static string Stamp(string file) {
        var info=new FileInfo(file);
        return info.Length+"-"+info.LastWriteTimeUtc.Ticks;
    }

    static void WriteFile(string file,string text) {
        var writing=file+".thebigradvio-writing";
        using(var stream=new FileStream(writing,FileMode.Create,FileAccess.Write,FileShare.None)) {
            var bytes=new UTF8Encoding(false).GetBytes(text);
            stream.Write(bytes,0,bytes.Length);
            stream.Flush(true);
        }
        if(File.Exists(file))File.Replace(writing,file,null);
        else File.Move(writing,file);
    }

    // The helpers can be in <root>/mods, <root>/bin/mods or a VISE plugins folder; the installer writes its manifest
    // to <root> or <root>/bin.
    static string FindManifest(string folder) {
        var parent=Directory.GetParent(folder.TrimEnd('\\','/'));
        for(int level=0;parent!=null && level<4;++level,parent=parent.Parent)
            foreach(var candidate in new[]{Path.Combine(parent.FullName,"TheBigRadVIo-install.json"),
                                           Path.Combine(parent.FullName,"bin","TheBigRadVIo-install.json")})
                if(File.Exists(candidate))return candidate;
        return null;
    }

    static string Hash(string file) {
        using(var sha=SHA256.Create())
        using(var stream=new FileStream(file,FileMode.Open,FileAccess.Read,FileShare.Read,1<<20))
            return BitConverter.ToString(sha.ComputeHash(stream)).Replace("-","").ToLowerInvariant();
    }

    static byte[] LoadRgb(string file) {
        using(var source=Image.FromFile(file))
        using(var square=new Bitmap(Width,Width,PixelFormat.Format24bppRgb)) {
            using(var graphics=Graphics.FromImage(square)) {
                graphics.InterpolationMode=InterpolationMode.HighQualityBicubic;
                graphics.Clear(Color.Black);
                // Centered and cropped to a square.
                int side=Math.Min(source.Width,source.Height);
                graphics.DrawImage(source,new Rectangle(0,0,Width,Width),
                    new Rectangle((source.Width-side)/2,(source.Height-side)/2,side,side),GraphicsUnit.Pixel);
            }
            var rgb=new byte[Width*Width*3];
            var data=square.LockBits(new Rectangle(0,0,Width,Width),ImageLockMode.ReadOnly,PixelFormat.Format24bppRgb);
            try {
                var row=new byte[Width*3];
                for(int y=0;y<Width;++y) {
                    System.Runtime.InteropServices.Marshal.Copy(data.Scan0+y*data.Stride,row,0,row.Length);
                    for(int x=0;x<Width;++x) { // BGR in memory
                        rgb[(y*Width+x)*3]=row[x*3+2]; rgb[(y*Width+x)*3+1]=row[x*3+1]; rgb[(y*Width+x)*3+2]=row[x*3];
                    }
                }
            } finally { square.UnlockBits(data); }
            return rgb;
        }
    }

    static double Distance(byte[] p,int a,double[] c) {
        double r=p[a]-c[0], g=p[a+1]-c[1], b=p[a+2]-c[2];
        return r*r+g*g+b*b;
    }
    // JavaScript Math.round for the non-negative values here.
    static int Round(double value) { return (int)Math.Floor(value+0.5); }
    static int Rgb565(byte[] p,int a) {
        return (Round(p[a]*31/255.0)<<11)|(Round(p[a+1]*63/255.0)<<5)|Round(p[a+2]*31/255.0);
    }
    static double[] Rgb888(int n) { return new[]{(n>>11)*255/31.0,((n>>5)&63)*255/63.0,(n&31)*255/31.0}; }

    static int S4k(int x,int y) {
        int[] bits={x&1,y&1,(y>>1)&1,(x>>1)&1,(x>>2)&1,(y>>2)&1,(x>>3)&1,(y>>3)&1,(x>>4)&1};
        int offset=0;
        for(int i=0;i<bits.Length;++i)offset|=bits[i]<<i;
        return ((y>>4)*2+(x>>5))*4096+offset*8;
    }

    // BC1 blocks in the S4K tiled order of the original texture.
    internal static byte[] Encode(byte[] rgb) {
        var tiled=new byte[TileSize];
        var pixels=new int[16];
        for(int y=0;y<64;++y) for(int x=0;x<64;++x) {
            for(int i=0;i<16;++i)pixels[i]=((y*4+(i>>2))*Width+x*4+(i&3))*3;
            int a=pixels[0], b=a, diameter=0;
            foreach(var p in pixels) foreach(var q in pixels) {
                int dr=rgb[p]-rgb[q], dg=rgb[p+1]-rgb[q+1], db=rgb[p+2]-rgb[q+2];
                int d=dr*dr+dg*dg+db*db;
                if(d>diameter) { a=p; b=q; diameter=d; }
            }
            int c0=Rgb565(rgb,a), c1=Rgb565(rgb,b);
            if(c0<c1) { int t=c0; c0=c1; c1=t; }
            var l=Rgb888(c0); var r=Rgb888(c1);
            var colors=new[]{l,r,new[]{(2*l[0]+r[0])/3,(2*l[1]+r[1])/3,(2*l[2]+r[2])/3},
                new[]{(l[0]+2*r[0])/3,(l[1]+2*r[1])/3,(l[2]+2*r[2])/3}};
            uint indices=0;
            for(int i=0;i<16;++i) {
                int best=0;
                for(int j=1;c0!=c1&&j<4;++j) if(Distance(rgb,pixels[i],colors[j])<Distance(rgb,pixels[i],colors[best])) best=j;
                indices|=(uint)best<<(i*2);
            }
            int at=S4k(x,y);
            tiled[at]=(byte)c0; tiled[at+1]=(byte)(c0>>8);
            tiled[at+2]=(byte)c1; tiled[at+3]=(byte)(c1>>8);
            BitConverter.GetBytes(indices).CopyTo(tiled,at+4);
        }
        return tiled;
    }

    static long Physical(uint word) { return (long)(word&0x03ffffff)*256; }
    static long Virtual(uint a,uint b) { return 0x1000+(long)(b&0xfffff)*0x4000+(long)(a>>30)*0x1000; }

    static byte[] ReadAt(FileStream file,long offset,int length) {
        var data=new byte[length];
        file.Position=offset;
        int done=0;
        while(done<length) {
            int got=file.Read(data,done,length-done);
            if(got<=0)throw new InvalidDataException("Truncated archive.");
            done+=got;
        }
        return data;
    }

    static void Copy(FileStream from,FileStream to,long start,long end) {
        var buffer=new byte[8<<20];
        from.Position=start;
        for(long at=start;at<end;) {
            int got=from.Read(buffer,0,(int)Math.Min(buffer.Length,end-at));
            if(got<=0)throw new InvalidDataException("Truncated archive.");
            to.Write(buffer,0,got);
            at+=got;
        }
    }

    static byte[] Inflate(byte[] zlib) {
        if(zlib.Length<6||(zlib[0]&0x0f)!=8)throw new InvalidDataException("Expected a zlib chunk.");
        using(var input=new MemoryStream(zlib,2,zlib.Length-2))
        using(var inflate=new DeflateStream(input,CompressionMode.Decompress))
        using(var output=new MemoryStream()) { inflate.CopyTo(output); return output.ToArray(); }
    }

    static byte[] Deflate(byte[] data) {
        using(var output=new MemoryStream()) {
            output.WriteByte(0x78); output.WriteByte(0xda);
            using(var deflate=new DeflateStream(output,CompressionLevel.Optimal,true)) deflate.Write(data,0,data.Length);
            uint s1=1, s2=0;
            foreach(var value in data) { s1=(s1+value)%65521; s2=(s2+s1)%65521; }
            uint adler=(s2<<16)|s1;
            output.WriteByte((byte)(adler>>24)); output.WriteByte((byte)(adler>>16));
            output.WriteByte((byte)(adler>>8)); output.WriteByte((byte)adler);
            return output.ToArray();
        }
    }

    internal static void Rewrite(string source,string destination,byte[] pixels) {
        using(var input=new FileStream(source,FileMode.Open,FileAccess.Read,FileShare.Read,1<<20))
        using(var output=new FileStream(destination,FileMode.Create,FileAccess.Write,FileShare.None,1<<20)) {
            long size=input.Length;
            var header=ReadAt(input,0,24);
            if(Encoding.ASCII.GetString(header,0,4)!="RDS5")throw new InvalidDataException("Expected RDS5.");
            int rows=(int)BitConverter.ToUInt32(header,4)-1;
            if(rows<=0||(long)rows*8>size-24)throw new InvalidDataException("Invalid chunk table.");
            var table=ReadAt(input,24,rows*8);
            long first=Physical(BitConverter.ToUInt32(table,0));
            if(first<24+table.Length||first>=size)throw new InvalidDataException("Invalid first chunk.");
            var prefix=ReadAt(input,0,(int)first);
            int found=-1;
            for(int i=0;i<rows-1;++i) {
                uint a=BitConverter.ToUInt32(table,i*8), b=BitConverter.ToUInt32(table,i*8+4);
                uint nextA=BitConverter.ToUInt32(table,i*8+8), nextB=BitConverter.ToUInt32(table,i*8+12);
                if(Virtual(a,b)<=WkttOffset&&Virtual(nextA,nextB)>=WkttOffset+TileSize) {
                    if(found>=0)throw new InvalidDataException("WKTT texture span is ambiguous.");
                    found=i;
                }
            }
            if(found<0)throw new InvalidDataException("WKTT texture not found.");
            uint ca=BitConverter.ToUInt32(table,found*8), cb=BitConverter.ToUInt32(table,found*8+4);
            uint na=BitConverter.ToUInt32(table,found*8+8), nb=BitConverter.ToUInt32(table,found*8+12);
            long start=Physical(ca), end=Physical(na), padBefore=cb>>20;
            if(((ca>>24)&0x3c)!=0x20||start<first||end>size||end<=start+padBefore)
                throw new InvalidDataException("Expected a supported zlib chunk.");
            var current=Inflate(ReadAt(input,start,(int)(end-start-padBefore)));
            long virtualStart=Virtual(ca,cb);
            if(current.Length!=Virtual(na,nb)-virtualStart)throw new InvalidDataException("Chunk size mismatch.");
            Array.Copy(pixels,0,current,WkttOffset-virtualStart,pixels.Length);
            var packed=Deflate(current);
            int pad=(256-packed.Length%256)%256;
            long delta=packed.Length+pad-(end-start);
            BitConverter.GetBytes((cb&0xfffff)|((uint)pad<<20)).CopyTo(prefix,28+8*found);
            for(int j=found+1;j<rows;++j) {
                int p=24+j*8;
                uint word=BitConverter.ToUInt32(prefix,p);
                long offset=Physical(word);
                if(offset==0)continue;
                long moved=offset+delta;
                if(moved%256!=0||moved<=0||moved/256>0x03ffffff)throw new InvalidDataException("Bad chunk relocation.");
                BitConverter.GetBytes((word&0xfc000000)|(uint)(moved/256)).CopyTo(prefix,p);
            }
            output.Write(prefix,0,prefix.Length);
            Copy(input,output,first,start);
            output.Write(packed,0,packed.Length);
            output.Write(new byte[pad],0,pad);
            Copy(input,output,end,size);
            output.Flush(true);
            if(output.Length!=size+delta)throw new InvalidDataException("Unexpected output size.");
        }
    }
}
