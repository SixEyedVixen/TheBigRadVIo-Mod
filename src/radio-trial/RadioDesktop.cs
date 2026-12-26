using System;
using System.Diagnostics;
using System.IO;
using System.IO.MemoryMappedFiles;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using Windows.Media.Control;
using Windows.Foundation;
using Windows.Storage.Streams;
using System.Windows.Forms;

internal static class RadioDesktop {
    const int Magic=0x53505231;
    const int Size=432;
    const int TextBytes=192;
    const int TrackOffset=32;
    const int ArtistOffset=224;
    const int DeviceTransportOffset=428;
    const int DeviceListening=1, DeviceStopped=2;
    static readonly object logLock=new object();
    static StreamWriter log;
    static CardState cardState;
    static ControlLink control;
    static readonly object controlLock=new object();
    static int gamePid;

    static ControlLink Control() {
        lock(controlLock) {
            if(control==null && gamePid>0) control=ControlLink.Open(gamePid);
            return control;
        }
    }

    [DllImport("kernel32.dll")] static extern ulong GetTickCount64();

    static void Note(string message) {
        lock(logLock) {
            if(log!=null)log.WriteLine(DateTime.Now.ToString("HH:mm:ss.fff")+" "+message);
        }
    }

    static bool PlayingStation(MemoryMappedViewAccessor view, ulong now) {
        ulong tick=view.ReadUInt64(8);
        return view.ReadInt32(4)==1 && tick!=0 && tick<=now && now-tick<3000;
    }

    static void WriteText(MemoryMappedViewAccessor view,int offset,int lengthOffset,string value) {
        var raw=new byte[TextBytes];
        var chars=(value??"").ToCharArray();
        int consumed, bytes;
        bool complete;
        Encoding.UTF8.GetEncoder().Convert(chars,0,chars.Length,raw,0,TextBytes-1,true,
                                           out consumed,out bytes,out complete);
        view.WriteArray(offset,raw,0,bytes+1);
        view.Write(lengthOffset,bytes);
    }

    static void Publish(MemoryMappedViewAccessor view,string title,string artist) {
        int sequence=view.ReadInt32(16);
        view.Write(16,sequence+1);
        Thread.MemoryBarrier();
        WriteText(view,TrackOffset,20,title);
        WriteText(view,ArtistOffset,24,artist);
        Thread.MemoryBarrier();
        view.Write(16,sequence+2);
    }

    static string Option(string folder, string section, string key, string fallback) {
        var value = new StringBuilder(8192);
        GetPrivateProfileString(section, key, fallback, value, (uint)value.Capacity,
            Path.Combine(folder, "TheBigRadVIo.ini"));
        return value.ToString();
    }

    // [Source] Mode in lower case, with the other accepted names replaced as in AudioSource.h and ControlBridge.h.
    internal static string SourceMode(string folder) {
        string mode = Option(folder, "Source", "Mode", "app").Trim().ToLowerInvariant();
        return mode == "spotify" ? "app" : mode == "ytm-rs" ? "ytmrs" : mode == "youtube-music-desktop" ? "ytmdesktop" :
            mode == "local" ? "folder" : mode;
    }

    static Func<GlobalSystemMediaTransportControlsSession,bool> SessionFilter(string folder) {
        var mode = SourceMode(folder);
        if (String.Equals(mode, "app", StringComparison.OrdinalIgnoreCase) ||
            String.Equals(mode, "spotify", StringComparison.OrdinalIgnoreCase))
            return session => SpotifyMetadataSource(session.SourceAppUserModelId);
        if (String.Equals(mode, "ytmdesktop", StringComparison.OrdinalIgnoreCase))
            return session => YTMusicMetadataSource(session.SourceAppUserModelId);
        if (String.Equals(mode, "ytmrs", StringComparison.OrdinalIgnoreCase) ||
            String.Equals(mode, "ytm-rs", StringComparison.OrdinalIgnoreCase))
            return session => YTMRsMetadataSource(session.SourceAppUserModelId);
        if (!String.Equals(mode, "external", StringComparison.OrdinalIgnoreCase)) return session => false;
        var image = Option(folder, "Source", "ExecutablePath", "");
        var selected = Option(folder, "Source", "SessionId", "");
        var names = new[]{"vlc.exe", "AppleMusic.exe", "TIDAL.exe", "Deezer.exe"};
        if (image.Length < 4 || image[1] != ':' || image[2] != '\\' || !File.Exists(image) ||
            !names.Contains(Path.GetFileName(image), StringComparer.OrdinalIgnoreCase) || String.IsNullOrWhiteSpace(selected))
            return session => false;
        // A browser session can represent any tab in the browser process.
        if (new[]{"chrome", "firefox", "msedge", "opera", "vivaldi", "brave", "discord"}.Any(
            id => selected.IndexOf(id, StringComparison.OrdinalIgnoreCase) >= 0)) return session => false;
        if (selected.IndexOf(Path.GetFileNameWithoutExtension(image),StringComparison.OrdinalIgnoreCase)<0) return session => false;
        return session => String.Equals(session.SourceAppUserModelId, selected, StringComparison.OrdinalIgnoreCase);
    }

    static GlobalSystemMediaTransportControlsSession UniqueSession(
        GlobalSystemMediaTransportControlsSessionManager manager,
        Func<GlobalSystemMediaTransportControlsSession,bool> filter) {
        var candidates = manager.GetSessions().Where(filter).Take(2).ToArray();
        return candidates.Length == 1 ? candidates[0] : null;
    }

    static void Transport(GlobalSystemMediaTransportControlsSession session, int commands) {
        var info = session.GetPlaybackInfo();
        Task<bool> pending = null;
        if ((commands & 1) != 0) {
            if (info.PlaybackStatus == GlobalSystemMediaTransportControlsSessionPlaybackStatus.Playing) {
                if (info.Controls.IsPauseEnabled) pending = session.TryPauseAsync().AsTask();
            } else if (info.Controls.IsPlayEnabled) pending = session.TryPlayAsync().AsTask();
        } else if ((commands & 2) != 0 && info.Controls.IsNextEnabled) pending = session.TrySkipNextAsync().AsTask();
        else if ((commands & 4) != 0 && info.Controls.IsPreviousEnabled) pending = session.TrySkipPreviousAsync().AsTask();
        if (pending != null) pending.Wait(750);
    }

    // The pause flag is separate from the spatial audio and radio-selection state.
    static EventWaitHandle OpenTransportEvent(int pid) {
        try { return new EventWaitHandle(false, EventResetMode.AutoReset, @"Local\TheBigRadVIo-Transport-"+pid); }
        catch (UnauthorizedAccessException) { return null; }
        catch (WaitHandleCannotBeOpenedException) { return null; }
        catch (IOException) { return null; }
    }

    static bool ChangePlayback(GlobalSystemMediaTransportControlsSession session, bool play, bool allowStopped=false) {
        var info=session.GetPlaybackInfo();
        var expected = play ? GlobalSystemMediaTransportControlsSessionPlaybackStatus.Paused
                            : GlobalSystemMediaTransportControlsSessionPlaybackStatus.Playing;
        if ((info.PlaybackStatus != expected && !(play && allowStopped &&
            info.PlaybackStatus == GlobalSystemMediaTransportControlsSessionPlaybackStatus.Stopped)) ||
            (play ? !info.Controls.IsPlayEnabled : !info.Controls.IsPauseEnabled)) return false;
        using (var cancellation=new CancellationTokenSource()) {
            var action=play ? session.TryPlayAsync().AsTask(cancellation.Token) : session.TryPauseAsync().AsTask(cancellation.Token);
            if (action.Wait(750)) return action.Result;
            cancellation.Cancel();
            return false;
        }
    }

    static void WatchGamePause(MemoryMappedViewAccessor view, ManualResetEvent stop,
                               EventWaitHandle transportReady, Func<GlobalSystemMediaTransportControlsSession,bool> filter,
                               bool autoPlayOnTune) {
        try {
            var request=GlobalSystemMediaTransportControlsSessionManager.RequestAsync().AsTask();
            if(!request.Wait(4000)) { Note("Media pause control initialization timed out.");return; }
            var manager=request.Result;
            GlobalSystemMediaTransportControlsSession owner=null;
            bool receiverOwned=false, sawPaused=false, inMenu=false, seenReceiver=false;
            int lastDevice=0, lastCommand=0;
            ulong nextExtras=0;
            var wakes=transportReady==null ? new WaitHandle[]{stop} : new WaitHandle[]{stop,transportReady};
            while (WaitHandle.WaitAny(wakes,100)!=0) {
                try { DesktopExtras(manager,filter,ref nextExtras); }
                catch(Exception e) { Note("Media extras failed: "+e.GetBaseException().Message); }
                int gameState=view.ReadInt32(28);
                bool entered=gameState==2&&!inMenu;
                if (gameState!=0) inMenu=gameState==2;
                try {
                    ulong now=GetTickCount64(), tick=view.ReadUInt64(8);
                    if (tick==0 || tick>now || now-tick>1000) continue;
                    int device=view.ReadInt32(DeviceTransportOffset), mode=device&3;
                    bool receiverChanged=!inMenu && device!=lastDevice;
                    if (receiverChanged) lastDevice=device;
                    int command=view.ReadInt32(416);
                    if (command!=lastCommand) {
                        lastCommand=command;
                        if (view.ReadInt32(420)==1 && now-tick<=400) {
                            var chosen=UniqueSession(manager,filter);
                            if (chosen!=null) {
                                if ((command&1)!=0) owner=null;
                                Transport(chosen,command&7);
                                continue;
                            }
                        }
                    }
                    bool initialTune=receiverChanged && mode==DeviceListening && !seenReceiver;
                    if (receiverChanged && mode==DeviceListening) seenReceiver=true;
                    if (owner!=null) {
                        if (!Object.Equals(UniqueSession(manager,filter),owner)) {
                            owner=null;
                            continue;
                        }
                        var status=owner.GetPlaybackInfo().PlaybackStatus;
                        if (status==GlobalSystemMediaTransportControlsSessionPlaybackStatus.Paused) sawPaused=true;
                        else if (sawPaused || status==GlobalSystemMediaTransportControlsSessionPlaybackStatus.Stopped) {
                            // Changes made through Windows give control back to the listener.
                            owner=null;
                            continue;
                        }
                        if (mode==DeviceStopped) receiverOwned=true;
                        bool resume=ShouldResumePause(receiverOwned,inMenu,mode,sawPaused);
                        if (resume && view.ReadInt32(DeviceTransportOffset)==device && view.ReadInt32(28)!=2) {
                            Note(ChangePlayback(owner,true) ? "Media resumed." : "Media resume not confirmed.");
                            owner=null;
                        }
                        continue;
                    }
                    bool powerOff=receiverChanged && mode==DeviceStopped;
                    if (!powerOff && !initialTune && !(entered && view.ReadInt32(420)==1)) continue;
                    var session=UniqueSession(manager,filter);
                    if (session==null || view.ReadInt32(DeviceTransportOffset)!=device) continue;
                    var state=session.GetPlaybackInfo().PlaybackStatus;
                    if (initialTune && !entered) {
                        // The YouTube Music opt-in applies only to the first tune-in.
                        if (autoPlayOnTune && (state==GlobalSystemMediaTransportControlsSessionPlaybackStatus.Paused ||
                                               state==GlobalSystemMediaTransportControlsSessionPlaybackStatus.Stopped))
                            Note(ChangePlayback(session,true,true) ? "Tune-in: play accepted." : "Tune-in: play not confirmed.");
                    } else if (state==GlobalSystemMediaTransportControlsSessionPlaybackStatus.Playing && ChangePlayback(session,false)) {
                        owner=session;
                        receiverOwned=powerOff;
                        sawPaused=false;
                        Note(powerOff ? "Receiver off: media paused." : "Game menu: media paused.");
                    }
                } catch(Exception e) {
                    owner=null;
                    Note("Media pause control failed: "+e.GetBaseException().Message);
                }
            }
            if (owner!=null && !receiverOwned && Object.Equals(UniqueSession(manager,filter),owner) &&
                owner.GetPlaybackInfo().PlaybackStatus==GlobalSystemMediaTransportControlsSessionPlaybackStatus.Paused)
                ChangePlayback(owner,true);
        } catch(Exception e) { Note("Media pause control unavailable: "+e.GetBaseException().Message); }
    }

    // Seek, repeat and shuffle for desktop players, through Windows media controls.
    static void DesktopExtras(GlobalSystemMediaTransportControlsSessionManager manager,
                              Func<GlobalSystemMediaTransportControlsSession,bool> filter, ref ulong nextState) {
        var link=Control();
        if(link==null)return;
        int commands=link.Take(ControlLink.Commands), seek=link.Take(ControlLink.SeekSeconds);
        ulong now=GetTickCount64();
        if(commands==0 && seek==0 && now<nextState)return;
        nextState=now+1000;
        var session=UniqueSession(manager,filter);
        if(session==null)return;
        var info=session.GetPlaybackInfo();
        if(seek!=0) {
            var timeline=session.GetTimelineProperties();
            var position=timeline.Position;
            // Players refresh Position only now and then; it is the position at LastUpdatedTime.
            if(info.PlaybackStatus==GlobalSystemMediaTransportControlsSessionPlaybackStatus.Playing && timeline.LastUpdatedTime.Year>2000) {
                var elapsed=DateTimeOffset.Now-timeline.LastUpdatedTime;
                if(elapsed>TimeSpan.Zero && elapsed<TimeSpan.FromHours(6))position+=elapsed;
            }
            var target=position+TimeSpan.FromSeconds(seek);
            if(target<timeline.StartTime)target=timeline.StartTime;
            if(timeline.EndTime>timeline.StartTime && target>timeline.EndTime)target=timeline.EndTime;
            if(info.Controls.IsPlaybackPositionEnabled) session.TryChangePlaybackPositionAsync(target.Ticks).AsTask().Wait(750);
            link.Announce(seek>0?ControlLink.ActionSeekForward:ControlLink.ActionSeekBack);
        }
        if((commands&ControlLink.RepeatToggle)!=0 && info.Controls.IsRepeatEnabled) {
            var next=info.AutoRepeatMode==Windows.Media.MediaPlaybackAutoRepeatMode.Track ?
                Windows.Media.MediaPlaybackAutoRepeatMode.None : Windows.Media.MediaPlaybackAutoRepeatMode.Track;
            session.TryChangeAutoRepeatModeAsync(next).AsTask().Wait(750);
            link.Announce(ControlLink.ActionRepeat);
        }
        if((commands&ControlLink.ShuffleToggle)!=0 && info.Controls.IsShuffleEnabled) {
            session.TryChangeShuffleActiveAsync(!(info.IsShuffleActive??false)).AsTask().Wait(750);
            link.Announce(ControlLink.ActionShuffle);
        }
        info=session.GetPlaybackInfo();
        link.Write(ControlLink.Repeat,info.AutoRepeatMode==Windows.Media.MediaPlaybackAutoRepeatMode.Track?-1:0);
        link.Write(ControlLink.Shuffle,(info.IsShuffleActive??false)?1:0);
    }

    static bool ShouldResumePause(bool receiverOwned, bool inMenu, int mode, bool sawPaused) {
        return sawPaused && !inMenu && (receiverOwned ? mode==DeviceListening : mode!=DeviceStopped);
    }

    static bool SpotifyMetadataSource(string id) {
        if(String.IsNullOrWhiteSpace(id))return false;
        int slash=id.LastIndexOfAny(new[]{'\\','/'});
        string app=id.Substring(slash+1);
        return String.Equals(app,"Spotify",StringComparison.OrdinalIgnoreCase) ||
               String.Equals(app,"Spotify.exe",StringComparison.OrdinalIgnoreCase) ||
               String.Equals(app,"Spotify.Spotify",StringComparison.OrdinalIgnoreCase) ||
               String.Equals(app,"SpotifyAB.SpotifyMusic",StringComparison.OrdinalIgnoreCase) ||
               app.StartsWith("SpotifyAB.SpotifyMusic_",StringComparison.OrdinalIgnoreCase) ||
               app.StartsWith("SpotifyAB.SpotifyMusic!",StringComparison.OrdinalIgnoreCase);
    }

    static bool YTMusicMetadataSource(string id) {
        if (String.IsNullOrWhiteSpace(id)) return false;
        int slash = id.LastIndexOfAny(new[]{'\\','/'});
        string app = id.Substring(slash + 1);
        return String.Equals(app, "youtube-music-desktop-app.exe", StringComparison.OrdinalIgnoreCase) ||
               String.Equals(app, "youtube-music-desktop-app", StringComparison.OrdinalIgnoreCase) ||
               String.Equals(app, "ytmdesktop", StringComparison.OrdinalIgnoreCase) ||
               app.StartsWith("com.squirrel.youtube-music-desktop-app", StringComparison.OrdinalIgnoreCase) ||
               app.StartsWith("com.squirrel.youtube_music_desktop_app", StringComparison.OrdinalIgnoreCase);
    }

    static bool YTMRsMetadataSource(string id) {
        if (String.IsNullOrWhiteSpace(id)) return false;
        int slash = id.LastIndexOfAny(new[]{'\\','/'});
        string app = id.Substring(slash + 1);
        return String.Equals(app, "ytm-rs.exe", StringComparison.OrdinalIgnoreCase) ||
               String.Equals(app, "ytm-rs", StringComparison.OrdinalIgnoreCase) ||
               String.Equals(app, "ytm_rs", StringComparison.OrdinalIgnoreCase);
    }

    static bool TryParseYTWindowTitle(string caption, out string title, out string artist) {
        title = artist = "";
        if (String.IsNullOrWhiteSpace(caption)) return false;
        const string suffix = " | YTMDesktop";
        const string mini = " | YTMDesktop - Miniplayer";
        string end = caption.EndsWith(mini, StringComparison.OrdinalIgnoreCase) ? mini : suffix;
        if (!caption.EndsWith(end, StringComparison.OrdinalIgnoreCase)) return false;
        string track = caption.Substring(0, caption.Length - end.Length);
        int split = track.LastIndexOf(" - ", StringComparison.Ordinal);
        if (split < 1 || split + 3 >= track.Length) return false;
        title = track.Substring(0, split).Trim();
        artist = track.Substring(split + 3).Trim();
        return title.Length > 0 && artist.Length > 0;
    }

    // ytm-rs sets its main window title to "Title - Artist", "Title" when the
    // artist is empty, or "YT Music" while idle. It has no YTMDesktop suffix.
    static bool TryParseYTMRsWindowTitle(string caption, out string title, out string artist) {
        title = artist = "";
        if (String.IsNullOrWhiteSpace(caption)) return false;
        string track = caption.Trim();
        if (String.Equals(track, "YT Music", StringComparison.OrdinalIgnoreCase)) return false;
        if (track.EndsWith(" | YTMDesktop", StringComparison.OrdinalIgnoreCase) ||
            track.EndsWith(" | YTMDesktop - Miniplayer", StringComparison.OrdinalIgnoreCase)) return false;
        int split = track.LastIndexOf(" - ", StringComparison.Ordinal);
        if (split > 0 && split + 3 < track.Length) {
            title = track.Substring(0, split).Trim();
            artist = track.Substring(split + 3).Trim();
        } else {
            title = track;
        }
        return title.Length > 0;
    }

    static bool YTWindowTrack(bool ytmRs, out string title, out string artist) {
        title = artist = "";
        string processName = ytmRs ? "ytm-rs" : "youtube-music-desktop-app";
        Process[] players;
        try { players = Process.GetProcessesByName(processName); }
        catch { return false; }
        try {
            foreach (var player in players) {
                try {
                    string track, performer;
                    bool parsed = ytmRs ? TryParseYTMRsWindowTitle(player.MainWindowTitle,out track,out performer)
                                        : TryParseYTWindowTitle(player.MainWindowTitle,out track,out performer);
                    if (!parsed) continue;
                    if (title.Length!=0 && (track!=title || performer!=artist)) {
                        title=artist="";
                        return false;
                    }
                    title=track;
                    artist=performer;
                } catch (InvalidOperationException) { } catch (System.ComponentModel.Win32Exception) { }
            }
        } finally { foreach (var player in players) player.Dispose(); }
        return title.Length!=0;
    }

    static int SessionPriority(GlobalSystemMediaTransportControlsSession session,
                               GlobalSystemMediaTransportControlsSession current) {
        int result=Object.Equals(session,current)?1:0;
        try {
            var status=session.GetPlaybackInfo().PlaybackStatus;
            if(status==GlobalSystemMediaTransportControlsSessionPlaybackStatus.Playing)return result+4;
            if(status==GlobalSystemMediaTransportControlsSessionPlaybackStatus.Paused)return result+2;
        } catch(Exception) {}
        return result;
    }

    static DateTimeOffset SessionUpdated(GlobalSystemMediaTransportControlsSession session) {
        try { return session.GetTimelineProperties().LastUpdatedTime; }
        catch(Exception) { return DateTimeOffset.MinValue; }
    }

    static string LogValue(string value) {
        value=value??"";
        return new string(value.Take(160).Select(ch=>Char.IsControl(ch)?' ':ch).ToArray());
    }

    static string SessionLabel(GlobalSystemMediaTransportControlsSession session) {
        if(session==null)return "(none)";
        string id=session.SourceAppUserModelId??"";
        return LogValue(id.Substring(id.LastIndexOfAny(new[]{'\\','/'})+1));
    }

    static byte[] ReadThumbnail(IRandomAccessStreamReference source) {
        if (source == null) return null;
        try {
            using(var cancel = new CancellationTokenSource(500)) {
                using(var stream=source.OpenReadAsync().AsTask(cancel.Token).GetAwaiter().GetResult()) {
                    if(stream.Size==0||stream.Size>1024*1024)return null;
                    using(var reader=new DataReader(stream)) {
                        var size=reader.LoadAsync((uint)stream.Size).AsTask(cancel.Token).GetAwaiter().GetResult();
                        if(size==0||size>1024*1024)return null;
                        var bytes=new byte[size];
                        reader.ReadBytes(bytes);
                        return bytes;
                    }
                }
            }
        } catch(Exception) { return null; }
    }

    static CardSettings ReadCardSettings(string folder) {
        Func<string,int,int,int,int> read=(name,fallback,min,max)=>{
            int value;
            return Int32.TryParse(Option(folder,"Card",name,""),out value) ? Math.Min(max,Math.Max(min,value)) : fallback;
        };
        return new CardSettings {Enabled=read("Enabled",0,0,1)==1, AutoShow=read("AutoShow",1,0,1)==1,
            X=read("X",95,0,100), Y=read("Y",13,0,100), Scale=read("Size",20,12,35),
            Opacity=read("Opacity",94,25,100), Seconds=read("DurationSeconds",6,1,30), Hud=read("Hud",1,0,1)==1};
    }

    // YouTube Music apps can advance their window caption while Windows still reports the previous
    // track. A newly changed GSMTC pair always takes precedence over an older caption.
    sealed class YTTrack {
        string lastTitle, lastArtist, windowTitle, windowArtist;
        bool useWindow;

        internal void Resolve(ref string title, ref string artist, string captionTitle, string captionArtist) {
            bool mediaValid = !String.IsNullOrWhiteSpace(title);
            bool mediaChanged = mediaValid && (title != lastTitle || artist != lastArtist);
            // ytm-rs can report a title without an artist; YTMDesktop captions always include both.
            bool captionValid = !String.IsNullOrWhiteSpace(captionTitle);
            bool captionChanged = captionValid && (captionTitle != windowTitle || captionArtist != windowArtist);
            if (mediaChanged) {
                lastTitle = title;
                lastArtist = artist;
                useWindow = false;
            } else if (captionChanged) {
                useWindow = true;
            }
            if (captionValid) {
                windowTitle = captionTitle;
                windowArtist = captionArtist;
                if (!mediaValid || useWindow) {
                    title = captionTitle;
                    artist = captionArtist;
                }
            }
        }
    }

    static int YTMetadataDelay(bool selected, int followups) {
        if (followups == 2) return 90;
        if (followups == 1) return 180;
        return selected ? 350 : 2000;
    }

    static void WatchYTWindow(string name, ManualResetEvent stop, bool ytmRs) {
        using(var map=MemoryMappedFile.OpenExisting(name,MemoryMappedFileRights.ReadWrite))
        using(var view=map.CreateViewAccessor(0,Size,MemoryMappedFileAccess.ReadWrite)) {
            string lastTitle=null, lastArtist=null;
            do {
                string title, artist;
                if (YTWindowTrack(ytmRs,out title,out artist) && (title!=lastTitle || artist!=lastArtist)) {
                    Publish(view,title,artist);
                    lastTitle=title;
                    lastArtist=artist;
                }
            } while (!stop.WaitOne(YTMetadataDelay(view.ReadInt32(420)==1,0)));
        }
    }

    static void TrackWatcher(string name, ManualResetEvent stop, Func<GlobalSystemMediaTransportControlsSession,bool> filter,
                             Func<bool> cardWanted, string sourceLabel, bool mediaNotices) {
        bool ytmRs = String.Equals(sourceLabel,"ytm-rs",StringComparison.OrdinalIgnoreCase);
        bool ytm = ytmRs || String.Equals(sourceLabel,"YTMDesktop",StringComparison.OrdinalIgnoreCase);
        var ytTrack = ytm ? new YTTrack() : null;
        try {
            using(var map=MemoryMappedFile.OpenExisting(name,MemoryMappedFileRights.ReadWrite))
            using(var view=map.CreateViewAccessor(0,Size,MemoryMappedFileAccess.ReadWrite))
            using(var changed=new AutoResetEvent(true)) {
                var request=GlobalSystemMediaTransportControlsSessionManager.RequestAsync().AsTask();
                if(!request.Wait(4000)) {
                    if (ytm) throw new TimeoutException("GSMTC initialization timed out.");
                    Note("Media metadata initialization timed out.");
                    if(mediaNotices)view.Write(424,1);
                    return;
                }
                var manager=request.Result;
                GlobalSystemMediaTransportControlsSession observed=null;
                Note("GSMTC metadata manager ready.");
                int sessionEvents=0, mediaEvents=0, currentEvents=0;
                TypedEventHandler<GlobalSystemMediaTransportControlsSessionManager,SessionsChangedEventArgs> sessionsChanged =
                    (sender,args)=>{Interlocked.Increment(ref sessionEvents);Signal(changed);};
                TypedEventHandler<GlobalSystemMediaTransportControlsSession,MediaPropertiesChangedEventArgs> mediaChanged =
                    (sender,args)=>{Interlocked.Increment(ref mediaEvents);Signal(changed);};
                TypedEventHandler<GlobalSystemMediaTransportControlsSessionManager,CurrentSessionChangedEventArgs> currentChanged =
                    (sender,args)=>{Interlocked.Increment(ref currentEvents);Signal(changed);};
                string lastTitle=null, lastArtist=null;
                byte[] artwork=null;
                bool renderedCard=false;
                bool hadError=false, timedOut=false;
                string previousInventory=null;
                int wake;
                manager.SessionsChanged+=sessionsChanged;
                try {
                    manager.CurrentSessionChanged+=currentChanged;
                    var signals=new WaitHandle[]{stop,changed};
                    int followups=0;
                    while((wake=WaitHandle.WaitAny(signals,ytm ? YTMetadataDelay(view.ReadInt32(420)==1,followups) : 2000))!=0) {
                        if(wake!=WaitHandle.WaitTimeout) {
                            if(stop.WaitOne(ytm ? 45 : 150))break;
                            followups=2;
                        } else if(followups>0) --followups;
                        try {
                            int sessions=Interlocked.Exchange(ref sessionEvents,0);
                            int media=Interlocked.Exchange(ref mediaEvents,0);
                            int focus=Interlocked.Exchange(ref currentEvents,0);
                            bool renderCard=cardWanted(); // can be turned on in the settings window at any time
                            var current=manager.GetCurrentSession();
                            var available=manager.GetSessions();
                            var candidates=available.Where(filter).ToList();
                            if(current!=null&&filter(current)&&!candidates.Contains(current))
                                candidates.Add(current);
                            var session=candidates.OrderByDescending(item=>SessionPriority(item,current))
                                .ThenByDescending(SessionUpdated).ThenByDescending(item=>Object.Equals(item,observed))
                                .FirstOrDefault();
                            // Ranking YouTube Music sessions here only selects read-only metadata. Transport still requires a unique player.
                            if(!ytm && sourceLabel!="Spotify" && candidates.Count!=1)session=null;
                            string inventory=String.Format("total={0} matching={1}", available.Count,candidates.Count);
                            if(inventory!=previousInventory||!Object.Equals(session,observed)) {
                                Note("GSMTC sessions "+inventory+" selected="+SessionLabel(session));
                                previousInventory=inventory;
                            }
                            if(!Object.Equals(session,observed)) {
                                if(observed!=null) {
                                    try { observed.MediaPropertiesChanged-=mediaChanged; }
                                    catch(Exception e) { Note("GSMTC unsubscribe failed: "+e.GetType().Name); }
                                }
                                observed=session;
                                if(observed!=null) {
                                    try { observed.MediaPropertiesChanged+=mediaChanged; }
                                    catch(Exception e) { Note("GSMTC subscribe failed; polling continues: "+e.GetType().Name); }
                                }
                            }
                            string title="",artist="";
                            IRandomAccessStreamReference thumbnail=null;
                            if(observed!=null) {
                                using(var cancel=new CancellationTokenSource()) {
                                    var requestTrack=observed.TryGetMediaPropertiesAsync().AsTask(cancel.Token);
                                    if(!requestTrack.Wait(750)) {
                                        cancel.Cancel();
                                        if(!timedOut)Note("GSMTC metadata read timed out for "+SessionLabel(observed));
                                        timedOut=true;
                                        if(!ytm)continue;
                                    } else {
                                        var track=requestTrack.Result;
                                        if(track==null && !ytm)continue;
                                        if(track!=null) {
                                            title=track.Title??"";
                                            artist=track.Artist??"";
                                            if(renderCard)thumbnail=track.Thumbnail;
                                        }
                                        timedOut=false;
                                    }
                                }
                            }
                            if (ytm) {
                                string captionTitle, captionArtist;
                                YTWindowTrack(ytmRs,out captionTitle,out captionArtist);
                                ytTrack.Resolve(ref title,ref artist,captionTitle,captionArtist);
                                if (String.IsNullOrWhiteSpace(title)) continue;
                                if (title==lastTitle && String.IsNullOrWhiteSpace(artist)) artist=lastArtist;
                            }
                            if(renderCard && observed!=null) {
                                if(title!=lastTitle||artist!=lastArtist||sessions!=0||!renderedCard)artwork=ReadThumbnail(thumbnail);
                                var timeline=observed.GetTimelineProperties();
                                var playing=observed.GetPlaybackInfo().PlaybackStatus==GlobalSystemMediaTransportControlsSessionPlaybackStatus.Playing;
                                double lag=playing?Math.Max(0,(DateTimeOffset.UtcNow-timeline.LastUpdatedTime).TotalMilliseconds):0;
                                Volatile.Write(ref cardState,new CardState {Title=title,Artist=artist,Source=sourceLabel,
                                    Position=(long)(timeline.Position-timeline.StartTime).TotalMilliseconds+(long)Math.Min(lag,60000),
                                    Duration=(long)(timeline.EndTime-timeline.StartTime).TotalMilliseconds,Playing=playing,
                                    Cover=artwork,Stamp=GetTickCount64()});
                            } else if(renderCard)Volatile.Write(ref cardState,null);
                            renderedCard=renderCard && observed!=null;
                            if(title!=lastTitle||artist!=lastArtist) {
                                Publish(view,title,artist);
                                Note(String.Format("GSMTC published seq={0} titleBytes={1} artistBytes={2} wake={3} sessionEvents={4} mediaEvents={5} currentEvents={6} app={7} title=<{8}> artist=<{9}>",
                                    view.ReadInt32(16),view.ReadInt32(20),view.ReadInt32(24),
                                    wake==WaitHandle.WaitTimeout?"poll":"signal",sessions,media,focus,
                                    SessionLabel(observed),LogValue(title),LogValue(artist)));
                                lastTitle=title;lastArtist=artist;
                            } else if(sessions!=0||media!=0) {
                                Note(String.Format("GSMTC metadata unchanged seq={0} sessionEvents={1} mediaEvents={2}",
                                    view.ReadInt32(16),sessions,media));
                            }
                            hadError=false;
                        } catch(Exception e) {
                            if(!hadError)Note(sourceLabel+" metadata read failed: "+e.GetBaseException().Message);
                            hadError=true;
                        }
                    }
                } finally {
                    manager.CurrentSessionChanged-=currentChanged;
                    manager.SessionsChanged-=sessionsChanged;
                    if(observed!=null)observed.MediaPropertiesChanged-=mediaChanged;
                }
            }
        } catch(Exception e) {
            Note(sourceLabel+" metadata unavailable: "+e.GetBaseException().Message);
            if (ytm && !stop.WaitOne(0)) {
                try { WatchYTWindow(name,stop,ytmRs); }
                catch(Exception error) { Note(sourceLabel+" window metadata unavailable: "+error.GetBaseException().Message); }
            }
        }
    }

    static void Signal(EventWaitHandle changed) {
        try { changed.Set(); }
        catch(ObjectDisposedException) { }
    }

    static bool MatchesViseLayout(string folder, string executable) {
        var install = new DirectoryInfo(folder);
        if (!File.Exists(Path.Combine(install.FullName, "TheBigRadVIoVise.asi"))) return false;
        for (var parent = install.Parent; parent != null && install.FullName.Length - parent.FullName.Length < 180; parent = parent.Parent) {
            if (File.Exists(Path.Combine(parent.FullName, "vise_core.dll"))) {
                string runner = Path.GetDirectoryName(Path.GetFullPath(executable));
                string host = String.Equals(parent.Name, "vise", StringComparison.OrdinalIgnoreCase) ?
                    parent.Parent.FullName : parent.FullName;
                return String.Equals(host, runner, StringComparison.OrdinalIgnoreCase) ||
                    String.Equals(host, Path.Combine(runner, "bin"), StringComparison.OrdinalIgnoreCase);
            }
        }
        return false;
    }

    static bool MatchesLarpLayout(string helperFolder, string executable) {
        var directory = Path.GetDirectoryName(Path.GetFullPath(executable));
        if (!RunnerIdentity.IsRunner(executable))
            return false;
        string mods = Path.GetFullPath(helperFolder).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
        if (String.Equals(mods, Path.Combine(directory, "mods"), StringComparison.OrdinalIgnoreCase))
            return true;
        var parent = Directory.GetParent(directory);
        // Tequila keeps its native version in a "native" folder below the one with "mods".
        string below = Path.GetFileName(directory);
        return parent != null && (String.Equals(below, "bin", StringComparison.OrdinalIgnoreCase) || String.Equals(below, "native", StringComparison.OrdinalIgnoreCase)) &&
               String.Equals(mods, Path.Combine(parent.FullName, "mods"), StringComparison.OrdinalIgnoreCase);
    }

    static int SelfTest() {
        var defaults=ReadCardSettings(Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "missing-card-config"));
        if(defaults.Enabled||!defaults.AutoShow||defaults.Seconds!=6||defaults.Opacity!=94)return 16;
        if(!defaults.Hud)return 17;
        if(!UpdateCheck.Newer("v2.1.0-ytmrs.2","2.1.0-ytmrs.1")||UpdateCheck.Newer("v2.0.9","2.1.0-ytmrs.1")||
           !UpdateCheck.Newer("v2.2.0","2.1.0-ytmrs.9")||UpdateCheck.Newer("nightly","2.1.0-ytmrs.1"))return 18;
        if(UpdateCheck.Newest("[{\"tag_name\":\"v2.0.1-ytmrs.2\"},{\"tag_name\":\"v2.1.0-ytmrs.3\"},{\"tag_name\":\"x\"}]")!="v2.1.0-ytmrs.3")return 19;
        var logoPixels=new byte[256*256*3];
        for(int i=0;i<logoPixels.Length;++i)logoPixels[i]=(byte)(i*7);
        if(LogoPatch.Encode(logoPixels).Length!=32768)return 20;
        string root = Path.GetFullPath("Test LARP");
        string bin = Path.Combine(root, "bin");
        string executable = Path.Combine(bin, "larp.exe");
        if (!MatchesLarpLayout(Path.Combine(root, "mods"), executable) ||
            !MatchesLarpLayout(Path.Combine(bin, "mods") + Path.DirectorySeparatorChar, executable) ||
            !MatchesLarpLayout(Path.Combine(root, "mods"), Path.Combine(root, "larp.exe")) ||
            !MatchesLarpLayout(Path.Combine(root, "mods"), Path.Combine(root, "native", "tequila.exe")) ||
            MatchesLarpLayout(Path.Combine(root, "mods"), Path.Combine(root, "other", "tequila.exe")) ||
            MatchesLarpLayout(Path.Combine(root, "other", "mods"), executable) ||
            MatchesLarpLayout(Path.Combine(bin, "mods"), Path.Combine(bin, "other.exe")) ||
            MatchesLarpLayout(Path.Combine(bin, "mods"), Path.Combine(root, "other", "bin", "larp.exe")))
            return 15;
        if(!SpotifyMetadataSource("SpotifyAB.SpotifyMusic_random!Spotify") ||
           !SpotifyMetadataSource(@"C:\Apps\Spotify.exe") ||
           !SpotifyMetadataSource("Spotify.Spotify") ||
           SpotifyMetadataSource("Browser.Spotify") || SpotifyMetadataSource(null))return 14;
        string ytmTitle, ytmArtist;
        if (!YTMusicMetadataSource("youtube-music-desktop-app.exe") ||
            !YTMusicMetadataSource("com.squirrel.youtube-music-desktop-app") ||
            YTMusicMetadataSource("Chrome") ||
            !TryParseYTWindowTitle("Track name - Performer | YTMDesktop", out ytmTitle, out ytmArtist) ||
            ytmTitle != "Track name" || ytmArtist != "Performer" ||
            !TryParseYTWindowTitle("Track name - Performer | YTMDesktop - Miniplayer", out ytmTitle, out ytmArtist) ||
            TryParseYTWindowTitle("YouTube Music - Google Chrome", out ytmTitle, out ytmArtist) ||
            !YTMRsMetadataSource("ytm-rs.exe") || !YTMRsMetadataSource(@"C:\Games\YTM RS\ytm-rs.exe") ||
            !YTMRsMetadataSource("ytm-rs") || !YTMRsMetadataSource("ytm_rs") ||
            YTMRsMetadataSource("youtube-music-desktop-app.exe") || YTMRsMetadataSource("Chrome") ||
            !TryParseYTMRsWindowTitle("Track name - Performer", out ytmTitle, out ytmArtist) ||
            ytmTitle != "Track name" || ytmArtist != "Performer" ||
            !TryParseYTMRsWindowTitle("Track - Remastered - Performer, Second", out ytmTitle, out ytmArtist) ||
            ytmTitle != "Track - Remastered" || ytmArtist != "Performer, Second" ||
            !TryParseYTMRsWindowTitle("Track name", out ytmTitle, out ytmArtist) ||
            ytmTitle != "Track name" || ytmArtist != "" ||
            TryParseYTMRsWindowTitle("YT Music", out ytmTitle, out ytmArtist) ||
            TryParseYTMRsWindowTitle("Track | YTMDesktop", out ytmTitle, out ytmArtist)) return 18;
        if (ShouldResumePause(true,false,DeviceListening,false) ||
            ShouldResumePause(true,false,DeviceStopped,true) ||
            ShouldResumePause(true,true,DeviceListening,true) ||
            !ShouldResumePause(true,false,DeviceListening,true) ||
            !ShouldResumePause(false,false,0,true)) return 25;
        var yt = new YTTrack();
        ytmTitle="First"; ytmArtist="A";
        yt.Resolve(ref ytmTitle,ref ytmArtist,"First","A");
        if (ytmTitle!="First" || ytmArtist!="A") return 21;
        yt.Resolve(ref ytmTitle,ref ytmArtist,"Second","B");
        if (ytmTitle!="Second" || ytmArtist!="B") return 22;
        ytmTitle="First"; ytmArtist="A";
        yt.Resolve(ref ytmTitle,ref ytmArtist,"Second","B");
        if (ytmTitle!="Second" || ytmArtist!="B") return 23;
        ytmTitle="Third"; ytmArtist="C";
        yt.Resolve(ref ytmTitle,ref ytmArtist,"Second","B");
        if (ytmTitle!="Third" || ytmArtist!="C" || YTMetadataDelay(true,0)>=YTMetadataDelay(false,0)) return 24;
        var ytSolo = new YTTrack();
        ytmTitle=""; ytmArtist="";
        ytSolo.Resolve(ref ytmTitle,ref ytmArtist,"Solo title","");
        if (ytmTitle!="Solo title" || ytmArtist!="") return 27;
        using(var map=MemoryMappedFile.CreateNew(null,Size))
        using(var view=map.CreateViewAccessor()) {
            view.Write(8,1000UL);
            view.Write(4,1);
            if(!PlayingStation(view,1050)||PlayingStation(view,4100))return 10;
            view.Write(4,0);
            if(PlayingStation(view,1050))return 11;
            Publish(view,"Canción ♪","Artista");
            int length=view.ReadInt32(20);
            var title=new byte[length+1];
            view.ReadArray(TrackOffset,title,0,title.Length);
            if(view.ReadInt32(16)!=2||view.ReadInt32(24)!=7||title[length]!=0||
                Encoding.UTF8.GetString(title,0,length)!="Canción ♪")return 12;
            Publish(view,new string('é',300),"");
            length=view.ReadInt32(20);
            title=new byte[length+1];
            view.ReadArray(TrackOffset,title,0,title.Length);
            if(length>=TextBytes||length%2!=0||title[length]!=0||view.ReadInt32(16)!=4)return 13;
        }
        return 0;
    }

    [DllImport("kernel32.dll", CharSet=CharSet.Unicode)]
    static extern uint GetPrivateProfileString(string section, string key, string fallback,
        StringBuilder value, uint size, string path);

    static bool FolderMode(string folder) {
        return SourceMode(folder) == "folder";
    }

    // The UI thread: the tray icon and settings window, and the media card and HUD (which stay hidden when off).
    static void WaitForGame(string folder, Process game, EventWaitHandle lifetime, MemoryMappedViewAccessor view, Func<bool> folderMode, CardSettings settings) {
        ShowCard(folder,game,lifetime,view,folderMode,settings);
    }

    // Settings saved in the window: the card reads these fields on every tick.
    static void ReloadCard(string folder, CardSettings settings) {
        var fresh=ReadCardSettings(folder);
        settings.Enabled=fresh.Enabled; settings.AutoShow=fresh.AutoShow; settings.Hud=fresh.Hud;
        settings.X=fresh.X; settings.Y=fresh.Y; settings.Scale=fresh.Scale;
        settings.Opacity=fresh.Opacity; settings.Seconds=fresh.Seconds;
    }

    [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.NoInlining)]
    static void ShowCard(string folder, Process game, EventWaitHandle lifetime, MemoryMappedViewAccessor view, Func<bool> folderMode, CardSettings settings) {
        Application.EnableVisualStyles();
        using(var card=new MediaCard(settings,game,lifetime,view,folderMode,()=>Volatile.Read(ref cardState),Control))
        using(new WheelVolume(settings,game,view,Control))
        using(var tray=Option(folder,"UI","TrayIcon","1")=="0" ? null : new SettingsTray(folder,()=>ReloadCard(folder,settings))) {
            card.FormClosed+=(sender,args)=>Application.ExitThread();
            Application.Run();
        }
    }

    // Starts the media workers for [Source] Mode and restarts them when the plugin switches the source.
    static void Supervise(string folder, string name, int pid, MemoryMappedViewAccessor view, CardSettings card,
                          Process game, EventWaitHandle lifetime, WaitHandle shutdown, Action<bool> reportLocal) {
        string running=null;
        ManualResetEvent stop=null;
        EventWaitHandle transportReady=null;
        Thread metadata=null, pause=null;
        Action stopWorkers=()=>{
            if(stop==null)return;
            stop.Set();
            bool pauseStopped=pause==null||pause.Join(1100);
            if(pauseStopped&&transportReady!=null)transportReady.Dispose();
            if((metadata==null||metadata.Join(1000))&&pauseStopped)stop.Dispose();
            stop=null; transportReady=null; metadata=null; pause=null;
        };
        try {
            do {
                if(game.HasExited||lifetime.WaitOne(0))break;
                string selectedSource=SourceMode(folder);
                if(selectedSource==running)continue;
                stopWorkers();
                if(running!=null)Note("Source switched to "+selectedSource+".");
                running=selectedSource;
                bool local=selectedSource=="folder";
                reportLocal(local);
                Volatile.Write(ref cardState,null);
                if(local)continue;
                stop=new ManualResetEvent(false);
                var workerStop=stop;
                transportReady=OpenTransportEvent(pid);
                var workerTransport=transportReady;
                var filter=SessionFilter(folder);
                bool ytmDesktopMode=selectedSource=="ytmdesktop";
                bool ytmRsMode=selectedSource=="ytmrs";
                string label=selectedSource=="external" ?
                    Path.GetFileNameWithoutExtension(Option(folder,"Source","ExecutablePath","")) :
                    ytmDesktopMode ? "YTMDesktop" : ytmRsMode ? "ytm-rs" : "Spotify";
                bool notices=Option(folder,"UI","MediaNotices","0")=="1";
                metadata=new Thread(()=>TrackWatcher(name,workerStop,filter,()=>card.Enabled||card.Hud,label,notices));
                metadata.IsBackground=true;
                metadata.Start();
                bool autoPlayOnTune=(ytmDesktopMode && Option(folder,"YTMDesktop","AutoPlayOnTune","0")=="1") ||
                    (ytmRsMode && Option(folder,"YTMRs","AutoPlayOnTune","0")=="1");
                pause=new Thread(()=>WatchGamePause(view,workerStop,workerTransport,filter,autoPlayOnTune));
                pause.IsBackground=true;
                pause.Start();
            } while(!shutdown.WaitOne(300));
        } catch(Exception e) {
            Note("Source supervisor stopped: "+e.GetBaseException().Message);
        } finally { stopWorkers(); }
    }

    [STAThread]
    static int Main(string[] args) {
        if(args.Length==1&&args[0]=="--self-test")return SelfTest();
        int pid;
        if(args.Length!=1||!Int32.TryParse(args[0],out pid)||pid<=0)return 2;
        string folder=AppDomain.CurrentDomain.BaseDirectory;
        string name=@"Local\TheBigRadVIo-Desktop-"+pid;
        try {
            using(var game=Process.GetProcessById(pid))
            using(var lifetime=EventWaitHandle.OpenExisting(@"Local\TheBigRadVIo-Stop-"+pid)) {
                using(var output=new StreamWriter(Path.Combine(folder,"TheBigRadVIoDesktop.log"),false)) {
                    log=output;
                    output.AutoFlush=true;
                    try {
                        if(!MatchesLarpLayout(folder,game.MainModule.FileName) && !MatchesViseLayout(folder,game.MainModule.FileName)) {
                            Note("Bridge rejected: TheBigRadVIoMetadata.exe does not match the ViceHook or VISE directories for this runner.");
                            return 3;
                        }
                        using(var map=MemoryMappedFile.OpenExisting(name,MemoryMappedFileRights.Read))
                        using(var view=map.CreateViewAccessor(0,Size,MemoryMappedFileAccess.Read)) {
                            if(view.ReadInt32(0)!=Magic) {
                                Note("Bridge rejected: unexpected shared memory signature.");
                                return 4;
                            }
                            Note("Connected to LARP native radio station.");
                            LogoPatch.FinishInterrupted(folder,Note);
                            var card=ReadCardSettings(folder);
                            gamePid=pid;
                            var shutdown=new ManualResetEvent(false);
                            var updates=new Thread(()=>UpdateCheck.Run(folder,Control,Note,shutdown));
                            updates.IsBackground=true;
                            updates.Start();
                            bool folderNow=FolderMode(folder);
                            var supervisor=new Thread(()=>Supervise(folder,name,pid,view,card,game,lifetime,shutdown,
                                local=>Volatile.Write(ref folderNow,local)));
                            supervisor.IsBackground=true;
                            supervisor.Start();
                            try {
                                WaitForGame(folder,game,lifetime,view,()=>Volatile.Read(ref folderNow),card);
                                Note("Game session ended. Stopping media workers.");
                            } finally {
                                shutdown.Set();
                                supervisor.Join(2500);
                            }
                            if(game.HasExited) LogoPatch.ApplyIfChanged(folder,Note);
                        }
                    } catch(Exception e) {
                        Note("Spotify helper stopped: "+e.GetBaseException().GetType().Name);
                        return 1;
                    } finally { lock(logLock){log=null;} }
                }
            }
            return 0;
        } catch(Exception e) {
            Note("Spotify helper stopped: "+e.GetBaseException().Message);
            return 1;
        }
    }
}
