# Kaiku development notes

The complete history of how Kaiku was built, stage by stage, with every detail and design decision. The
[README](../README.md) is the short version.

# Kaiku

A music player for Linux where the **local library is the main thing**. Qt 6 / QML UI, C++ core, libmpv for playback, TagLib for tags, SQLite for the library, MPRIS for media keys and desktop widgets.

Looks: Tokyo Night colours, Material 3 Expressive shapes (play button that morphs from circle to rounded square).

## Status

| Stage | What | State |
|---|---|---|
| 1 | Library scanner, SQLite database, playback with gapless + MPRIS, search | **done** |
| 2 | Albums / artists views, playlists, play queue (right-hand panel) | **done** |
| 3 | Metadata and cover-art editor (TagLib write support) | **done** |
| 4 | Lyrics: `.lrc` / Lyricsfile sidecar, embedded tags, LRCLIB fallback, synced highlighting | |
| 5 | Visualizer (cava or native FFT), polish | |

### What works now

- Add one or more music folders; the library is indexed in a background thread. Rescans are incremental (only files whose mtime/size changed are re-read), and rows vanish when their file is deleted or the folder is removed from the library. A folder that is missing (unplugged drive) keeps its rows until it comes back.
- Formats: Opus, Ogg Vorbis, MP3, M4A/AAC, FLAC, WAV, WMA, APE, WavPack, Musepack.
- Tags: title, artist, album artist, album, genre, track/disc number (`3/12` style), year (`2019-05-01` style), duration, bitrate, sample rate.
- Cover art: embedded (Opus/Vorbis `METADATA_BLOCK_PICTURE`, FLAC, MP4 `covr`, ID3 `APIC`) or a `cover.jpg` / `folder.png` etc. next to the files.
- Several artists on one song: repeated artist fields (two `ARTIST=` entries in an Opus/Vorbis/FLAC file, multiple values in ID3 or MP4) or one field split with `;` or ` / ` (with spaces) are separate artists. The song shows as "A, B", appears on each artist's page and counts for each on the Artists page, and its menu offers "Go to A" / "Go to B". A bare `/` or `,` is part of the name (`AC/DC`, `Tyler, The Creator`). "Various Artists" as album artist is not treated as a performer. Existing libraries are re-read once on first launch to pick this up.
- **Tag editor**: "Edit tags…" on any song's menu, or on the ⋮ of an album, artist or playlist page to edit all of its songs at once. Fields: title, artist (several: separate with `;`, written as separate values), album artist, album, genre, year, track and disc number, and the cover (choose an image, or remove it). With several songs, only the fields you touch are written (differing fields show "Mixed"); title and track number are only offered for a single song. Tags are written straight into the files (Opus, Ogg Vorbis, FLAC, MP3, M4A); the library, queue, player bar and MPRIS update at once, and playlists keep their songs. Saving reloads only what changed: the covers of other songs, albums and artists are not loaded again (each song's cover has its own version, which changes only when its cover is replaced or removed, and a rescan only drops the decoded covers when files were changed or removed), so nothing flashes grey. A chosen image is stored as it is (JPEG/PNG up to 1400 px), larger or other formats are scaled/converted to JPEG. **It changes your files**, so keep a backup of anything precious the first time.
- Search: case- and diacritics-insensitive (`bjork` finds *Björk*), every word has to match somewhere in title / artist / album artist / album / genre.
- Playback: gapless (the next track is queued in mpv ahead of time), seek, shuffle, repeat off/all/one, volume, mute, ReplayGain mode (`track` by default).
- MPRIS (`org.mpris.MediaPlayer2.kaiku`): play/pause/next/previous/stop, seek, `SetPosition`, volume, shuffle, loop status, a `Seeked` signal whenever the position jumps (including a song looping back to its start), full metadata including cover art (`mpris:artUrl`). Works with `playerctl`, media keys, and bars/widgets that read MPRIS.
- One click on a song starts it; the play queue is the list as currently shown (so searching first and clicking plays from the results).
- The mouse wheel scrolls about two rows (120 px) per notch in every list and grid (`wheelStep` in `qml/Theme.qml`; touchpads scroll by their exact pixels, doubled).
- **Albums**: a grid of covers. Click opens the album (big cover, track numbers, Play / Shuffle); the round play button on a card plays it without opening. Albums are grouped by album artist (or the folder) plus title, so two different "Night Drive" albums stay separate, `CD1`/`Disc 2` subfolders count as their parent folder, and compilations show "Various Artists".
- **Artists**: a grid of artists; an artist page lists their albums and all their songs.
- **Playlists**: create from the Playlists page or from any song's menu, rename, delete, add songs or a whole album, remove songs, reorder by dragging (or Move up / Move down in the menu). Playlists are stored by track id, so they survive rescans and renamed tags.
- **Queue**: the queue button next to the volume control (or `Ctrl+Q`) opens a panel on the right: the playing song under "Now playing", the rest under "Next up", songs already played above, dimmed. Click a song to jump to it, remove single songs from its ⋮ menu, or clear the lot. "Play next" and "Add to queue" are on every song's menu (right-click or the ⋮ button), and on the ⋮ of an album, artist or playlist page.
- Search filters whichever page you are on (songs, albums, artists, or the songs of an open album/artist). Back arrow or `Alt+←` returns from album/artist/playlist pages, step by step.
- **Lyrics**: the speech-bubble button next to the queue button (or `Ctrl+L`) opens a panel on the right (it shares the slot with the queue). Kaiku looks in this order: a [Lyricsfile](https://github.com/tranxuanthang/lyricsfile) (`<song>.lyricsfile.yaml`) or a `.lrc` next to the song (same name), lyrics in the file's tags (`LYRICS`, `SYNCEDLYRICS`, `UNSYNCEDLYRICS`, USLT in MP3), Kaiku's own cache, and finally [LRCLIB](https://lrclib.net) (no account or key). Synced lyrics highlight the current line and follow the song; click a line to seek, scrolling away stops the following until you press Resync. A song that starts over (a loop) keeps its lyrics and the view. Lyricsfiles (and enhanced LRC with `<mm:ss.xx>` word stamps) are word-synced: in the current line, words light up as they are sung. LRCLIB answers that carry a `lyricsfile` with word timings are used the same way (kept in the cache); when the best match has no word timings, one or two extra searches (with only the first half of the artist name, accepting artist names spelled almost the same) look for another upload of the same song (similar length) that has them, and the original match is kept if there is none; if the server sends no Lyricsfile at all, plain LRC lyrics are used as before. Kaiku has its own small YAML reader for this (no extra dependency). Unsynced lyrics are shown as plain text. LRCLIB is sent only the title, first artist, album and duration, and only when nothing local exists; the switch at the bottom of the panel turns it off. Answers (and "not found", retried after 30 days) are cached in Kaiku's data folder; "Save as .lrc" writes fetched lyrics next to the song (as `<name>.lyricsfile.yaml`, button "Save as Lyricsfile", when they are word-synced, so the words are not lost). Nothing is written to your music folders otherwise. `--debug-lyrics` logs where lyrics came from and every request.
- **Library** (the old "Songs" page): all songs as a list, or the **Folders** view, which shows the folders on disk like a file browser (breadcrumbs on top, click one to go up; a library folder with sub folders, the songs directly inside it below them; clicking a song plays it with that folder's songs queued). Both can be sorted with the **Sort** button by Title, Artist, Album or Duration, ascending or descending (Default is the usual album artist / album / track order, and has no direction); the order applies to what you play from the list too. The view and the sort are remembered. Searching always shows the matching songs as one flat list, whichever view is chosen. Folder names are listed in natural order (`Disc 2` before `Disc 10`).
- **Favorites**: the heart next to the song title in the player bar marks the playing song; "Add to favorites" is on every song's menu. The Favorites entry in the sidebar lists them, newest first, with search. They are stored in the library database, survive rescans and tag edits, and go away only if the file is removed from the library.
- **Links**: in every song list (and the player bar) each artist name is a link to that artist; the album name in a song list opens the album. Clicking them does not start the song.
- **Full-screen player**: the expand button at the right end of the player bar (or `F11`) opens it and puts the window in full screen; `Esc`, `F11` or the arrow at the bottom left closes it. The cover, heavily blurred, is the background; the cover with title, artist (a link) and album (a link) is on the left, the lyrics on the right (same behaviour as the lyrics panel, including Resync), and translucent controls and the spectrum bars run along the bottom. The lyrics always stop above the bars, with a gap. The background cover cross-fades when the song changes, and the cover on the left swaps with a short grow-and-fade, the lyrics slide smoothly to the next line (a long jump, like a seek, just jumps) and the lines at the top and bottom of the lyrics box fade out. A title or artist list that is too long for the left side slides back and forth instead of being cut. While the view is open, nothing behind it reacts, mouse or keyboard. The controls fade out after 5 seconds without mouse movement and the mouse cursor is hidden (through the application-wide override cursor, so nothing under the pointer can bring it back); both return when the mouse moves, and the bars stay. The bars come from Kaiku's own FFT: while the view is open, a second libmpv decodes the playing song (much faster than real time, to a temporary file that is deleted afterwards) and Kaiku turns it into 48 log-spaced bands at 30 frames per second, looked up by playback position, so seeking, pausing and looping stay in step. Nothing runs when the view is closed. When a song has no lyrics (instrumental, or none found) the cover and titles slide to the middle of the screen, and slide back when the next song has lyrics (while the next song's lyrics are still being looked up, the cover stays where it was, so a run of songs without lyrics does not make it swing back and forth). The queue button at the right of the controls replaces the lyrics with the play queue (same rows and menu as the queue panel: click a song to play it, "Clear" empties it); the cross in the queue or the button again brings the lyrics back.
- **Stats**: the last entry in the sidebar. Totals (songs, albums, artists, total duration and size), a *Listening activity* grid (a cell per day for the last 90 days, a week per column, darker means more plays), *Listening hours* (plays by hour of the day as a curve; the peak hour is marked and hovering shows any hour), *Audio formats* (a donut and a legend, by file type, each with its own colour; `.m4a` shows as M4A) and the top ten most played songs, albums and artists. Each card has a **View All** button that opens the whole ranking on a page of its own (Back returns to Stats). Clicking a song starts it and queues the rest of the ranking after it; clicking an album or an artist opens its page. A song counts as played after 30 seconds of listening, or half of it if it is shorter; skipping, seeking around and paused time do not count, and a song that loops or is started again counts again. Every credited artist of a song gets the play, and the album it is on gets it too. Plays are stored with the library (`plays` table, kept when you edit a song's tags, removed with the file), so the numbers start from zero the first time you run this version.
- **Recently played**: the queue panel (and the queue in the full-screen player) has two tabs, *Queue* and *Recently played*. The second lists the last 100 different songs you listened to, newest first (a song you heard twice is listed once, at its latest time). It uses the same rule as the stats: a song shows up once you have listened to 30 seconds of it (or half, if it is shorter), so a song you skip after ten seconds is not listed. Clicking a song plays it, with the songs listed after it queued; the usual song menu works on every row. The list is the play history of the stats, so it is kept between runs, follows tag edits, and loses songs whose files are removed. The Clear button belongs to the Queue tab only.
- **Home**: the page Kaiku opens on (first in the sidebar). A banner shows one *Featured album* (the same one all day, another tomorrow; albums with a cover and at least 3 songs are picked from): *Start listening* plays it, the heart hearts every song of it (filled when all are hearted), the three dots open the usual album menu, and a click on the banner opens the album. *Continue listening* lists the songs of the Recently played list, newest first; a click plays from there. *Recently added* lists albums, the one whose songs were added to the library last first. Rows page with the arrows, and the mouse wheel over a row scrolls the page. Hovering an album card shows a play button.
- **Downloads** (yt-dlp): the last page in the sidebar. Paste a link (or several, separated by spaces or lines) into the bar and press Enter; yt-dlp saves the audio and the list below shows each download with its progress, speed and time left, then *Done*, or the reason it failed. Up to two run at a time. Each row has Cancel while it runs, and afterwards Retry (failed or cancelled), Show in folder, and Remove; *Clear finished* empties the list. The list is remembered between runs. When a download finishes the library looks at its folders again, so the song appears on its own. The **Options** button (top right) holds: *Output directory* (where files go; by default a `Downloads` folder inside your first library folder), *Audio format* (MP3, M4A, Opus, FLAC, Vorbis, AAC, WAV, ALAC, or Best = no conversion), *Embed metadata*, *Embed thumbnail* and *Write thumbnail*. Kaiku needs `yt-dlp` (and `ffmpeg`) installed; the page says so if they are missing and picks them up when you press *Check again*. A link to a video that is part of a playlist downloads just that video; a link to a whole playlist downloads all of it. If the output directory is not a library folder, the page offers to add it. `KAIKU_YTDLP=/path/to/yt-dlp` runs another program instead.
- **Session restore**: Kaiku remembers what was playing. On the next launch the queue is back, the song that was playing is loaded and paused at the point you had reached, and Play carries on from there (nothing starts by itself). The queue is kept in its play order (so a shuffled queue stays as it was), and it is saved a moment after every change and every 5 seconds while playing, so a crash loses at most a few seconds. A song that was in its last second starts again from the top; songs that left the library drop out of the queue; if the current song's file is gone nothing is restored. Launches with `--play-row` or `--screenshot` neither restore nor save a session.
- **System tray**: closing the window hides Kaiku to a tray icon and the music keeps playing. Click the icon to show or hide the window (middle click plays / pauses); the right-click menu has Show / Hide Kaiku, Play/Pause, Next, Previous and **Quit**, which is the way to really exit (Ctrl+Q is the queue shortcut, so it does not quit). If the desktop has no tray (GNOME needs the AppIndicator extension), closing the window quits as before. Start with `KAIKU_NO_TRAY=1` to switch the tray off.
- **Smooth scrolling**: every list and page (Library, Albums, Artists, Favorites, Playlists, the queue and recently played tabs, the full-screen queue, Stats, the View All lists, lyrics, the tag editor) glides to its place on each mouse-wheel notch, and extra notches add to the glide. Touchpads already scroll smoothly and are used as they are. The glide time is `Theme.scrollDuration` (220 ms; 0 turns it off).
- **Settings**: the last item in the sidebar. *Library*: your folders (remove one, *Add folder*), *Scan now*, and *Watch folders for changes*. *Playback*: *Resume where you left off*, ReplayGain (Off / Track / Album) and online lyrics. *Window*: *Close to tray* and *Start minimised* (greyed out when the desktop has no tray) and *Smooth scrolling*. Everything is saved at once.
- **Live library**: with *Watch folders for changes* on (the default) the library rescans a moment after files or folders are added, removed or renamed in your library folders, so new songs appear without pressing refresh. Edits made inside an existing file are not noticed, at most about 4000 folders are watched, and `KAIKU_WATCH_DELAY_MS` changes the wait before a rescan.
- **Smart playlists**: a row at the top of the Playlists page. Five are built in: *Most played*, *Never played*, *Recently added*, *Played this week* and *Forgotten favorites*. **New smart playlist** (header) makes your own: pick *all* or *any* of the rules, each rule being a field (title, artist, album, genre, year, minutes, plays, added, last played, favorite), a test and a value, then an order and an optional limit. The editor shows how many songs match as you type. They update by themselves as you listen and heart songs; custom ones have Edit and Delete on their page, built-in ones are fixed. Custom ones are stored in `smart-playlists.json` in the data folder.
- **Drag and drop**: drag any song row (hold the left button and move). Drop it on the queue panel to put it where the line shows (or on the queue button to add it at the end), or on a playlist card on the Playlists page to add it there. Inside the queue, and on a playlist's own page, drag rows to reorder them; the song that is playing keeps playing when you move it. A list scrolls by itself when you hold a song near its top or bottom edge. Clicking a row still plays it.
- **Instrumental songs**: *Mark as instrumental* in the song menu (on a whole album or playlist it marks all of its songs) tells Kaiku the song has no words: no lyrics are looked up for it, online or on disk, and the lyrics panel says *Instrumental*. The same button is in the lyrics panel when nothing was found. *Not instrumental* undoes it. The marks are kept with the library.
- **Match on MusicBrainz**: *Match on MusicBrainz…* in the menu of a song, album or playlist (switch it off in Settings) opens a window that compares your tags with what [MusicBrainz](https://musicbrainz.org) knows. It searches with the artist, album and song title of your files (editable; with no album tag it looks the song up and lists the releases it is on) and lists the releases, the ones with as many songs as you have first. Pick one and your tags are on the left, MusicBrainz's on the right, with a tick for each field: *Album*, *Album artist*, *Year*, *Genre*, *Cover*, and for every song its *track number*, *title* and *artist*. Fields that already agree are greyed out; everything that differs is ticked except the genre (MusicBrainz genres are community tags), the artist (it keeps credits such as “feat.”) and a cover when you already have one. Songs are paired with the release's tracks by title, number and length; a song that matches nothing is shown as such and only gets the album-level fields. *All numbers / All titles / All artists* tick a whole column. The footer says how many changes go into how many files, and *Write tags* writes exactly the ticked ones (there is no undo, as in the tag editor). Only the artist, album and title you search for are sent, only when you press Search, at most one request a second as MusicBrainz asks; the cover comes from the Cover Art Archive. `KAIKU_MUSICBRAINZ_URL` and `KAIKU_COVERART_URL` point it at other servers.
- **MusicBrainz IDs**: the *IDs* line of the comparison is ticked by default: *Write tags* then also stores the release, release group and (per song) recording IDs in the files (`MUSICBRAINZ_ALBUMID`, `MUSICBRAINZ_RELEASEGROUPID`, `MUSICBRAINZ_TRACKID`, the same fields Picard writes). Kaiku reads the release ID back when it scans, so the next *Match on MusicBrainz…* on those songs opens straight on the release you chose (Back searches again), and the health page knows which songs are matched. The library is re-read once after updating, to pick the IDs up from your existing files.
- **Identify by sound**: for files with no useful tags, *Identify by sound* in the same window fingerprints up to three of the songs with `fpcalc` (Chromaprint; install it from your distribution, or set `KAIKU_FPCALC=/path/to/fpcalc`) and looks the fingerprints up on [AcoustID](https://acoustid.org). The releases that most of your songs are on come first, marked “by sound · 3 of 3 songs”; pick one and carry on as above. AcoustID needs an application key (free: acoustid.org/new-application): put it in Settings → *AcoustID key*, or in `KAIKU_ACOUSTID_KEY`. Only the fingerprints (not the audio) and the key are sent, when you press the button.
- **Library health**: the *Health* button on the Library page opens a list of what is missing or doubtful: no title, artist, album, track number, year, genre or cover; songs not matched on MusicBrainz; possible duplicates (same title and artist, lengths within 3 s). Each line shows how many songs, and opens them as a list with the usual song menu (*Edit tags…*, *Match on MusicBrainz…*, …); a line empties by itself as you fix the songs, and a category with nothing wrong shows a check mark. The last line, **No local lyrics**, lists songs that have no lyrics of their own: no usable `.lrc` or Lyricsfile next to the song and none in its tags (what Kaiku finds without going online; its cache of LRCLIB answers does not count, so a song whose lyrics were only fetched is listed until you use *Save as .lrc*). Songs marked as instrumental are left out. It is checked in the background every time the page opens (the line shows a percentage until it has an answer), it does not count against "all songs have the basic tags", and it needs no network.
- The player bar is docked along the bottom edge; the sidebar, pages and queue panel all end above it, so nothing scrolls behind it.
- **Search everything**: `Ctrl+K`, or the magnifier at the top right, opens one box that searches songs, albums, artists and playlists together (every word must match; accents and case are ignored; names that start with what you typed come first). Up / Down choose, `Enter` opens: a song starts playing, an album, artist or playlist opens its page. The box next to it still only filters the page you are on.
- **Rename and move files**: "Rename files…" on a song's menu (or the ⋮ of an album, artist or playlist page, or a selection) names the files from their tags. Type a pattern such as `%albumartist%/%album%/%track% - %title%` (parts: `%artist%`, `%albumartist%`, `%album%`, `%title%`, `%track%`, `%disc%`, `%year%`, `%genre%`; `/` starts a folder) or pick one of the four presets; the list shows every file's old and new name first. Folders are made inside the song's own library folder, the extension stays, characters that file systems dislike become `_`, and a song that has no track number simply loses the "01 - ". Names that already exist, or that two songs would share, are marked and skipped. A `.lrc` or `.lyricsfile.yaml` next to the song moves with it, and folders left empty are removed. The songs keep their identity, so favorites, playlists, play counts and the instrumental mark stay. The last pattern is remembered. Not possible while a scan runs. **It moves your files**, so check the list. A song that is queued to play next and gets moved while it plays is the one place this can stumble; clear and re-queue if a song refuses to start.
- **ReplayGain scanning**: Settings → Playback → *Measure loudness* writes ReplayGain tags into songs that have none (button *Songs without tags*; "Measure loudness (ReplayGain)" on a song's menu does the songs you chose, always all of them). It uses **ffmpeg** (install it from your distribution; `KAIKU_FFMPEG` points at another one) and measures with the EBU R128 meter, then writes track and album gain and peak (against -18 LUFS, the ReplayGain 2.0 reference). An album is always measured as a whole, since its gain depends on all of its songs; the album loudness is the length-weighted energy average of its songs (the usual shortcut, not a gated album measurement). Opus files get `R128_TRACK_GAIN` / `R128_ALBUM_GAIN`, as the Opus specification says, MP4 files get the iTunes free-form items, everything else `REPLAYGAIN_*` tags. Then the *Volume levelling* setting just works. **It changes your files** (tags only).
- **Undo**: "Clear" in the queue panel (or the full-screen queue) shows a message at the bottom with *Undo* (or `Ctrl+Z`) for 8 seconds; it brings back the queue, what was playing and the position. Starting something else to play ends it.
- **Duplicate cleanup**: Library health → possible duplicates → *Clean up…* lists every group of the same song (title and artist, lengths within 3 s), with the best copy marked to keep (better format and bitrate first, then tags and cover, then the most plays). Untick the copies you want to keep, and the rest go to the **desktop trash**, never deleted outright (`KAIKU_TRASH_DIR` sends them to a folder instead). Favorites, playlist places and play counts of a removed copy move over to the kept one.
- **Lyrics editor**: the pencil in the lyrics panel opens the lyrics as text. Type or paste lines; with the song playing or paused, `Stamp line` (or `Ctrl+Enter`) puts the current position, as `[mm:ss.xx]`, in front of the line the cursor is on and moves to the next one, so you time a song by listening. *Remove times* turns them back into plain lines. *Save* writes `<song>.lrc` next to the song (or rewrites the `.lyricsfile.yaml` if there is one, which loses its word times) and the panel shows it at once. Empty text is not saved.
- **Keyboard shortcuts**: Settings → *Keyboard shortcuts* (or `Ctrl+/`) lists every shortcut. Click a row and press the new keys to change one; Escape cancels; a combination another action uses is refused. *Reset* puts one back, *Reset all* all of them. Changes are saved at once.
- **Gapless and crossfade**: songs always follow each other gaplessly (the next one is queued in mpv ahead of time). Settings → Playback → *Crossfade* (Off, 2, 4, 6, 8 or 12 s) makes the end of a song fade out while the next one fades in, at equal power. *Keep albums gapless* (on by default) leaves out the fade between songs that follow each other on the same album (the next track number on that album), so live and concept albums stay as they were made. mpv cannot crossfade by itself, so Kaiku starts a second mpv for it when the first fade is due: the next song is loaded there, takes over at once (the queue, the bar and the media keys move on at the start of the fade) and the first one plays out its last seconds, quieter and quieter. Songs shorter than twice the fade plus 2 s are not faded into, "next" and "previous" and clicking a song never fade (they switch at once, also in the middle of a fade), and repeat-one loops without a fade. The fade curve is a plain equal-power curve on mpv's volume setting; it was checked by its volume steps and its behaviour (no sound card in the tests), so tell me if it sounds uneven.
- **Fetch lyrics for the whole "No local lyrics" list**: the *Fetch lyrics…* button on that Library health line asks first, then asks LRCLIB about the songs one at a time (title, first artist, album, length; the first lookup is `/get`, then a `/search` whose result has to be within 3 s of the song's length; word-synced beats line-synced beats plain). What is found is saved next to the song: a `.lrc`, or a `.lyricsfile.yaml` when the lyrics have word timings; a song that has an empty or unusable `.lrc` gets it replaced, a usable file is never overwritten. Songs that got lyrics of their own in the meantime are skipped. The line shows the progress with a *Stop* button, and a summary when it is over (saved, not on LRCLIB, instrumental on LRCLIB, failed). Songs LRCLIB says are instrumental are only counted, not marked: mark them yourself if they are. Three failed requests in a row (offline, rate-limited) end the run. The list is checked again when it finishes.
- **Bulk tag editing**: select several songs (or open an album, artist or playlist menu), *Edit tags…*, then *Find and replace…*. Three kinds of change, each with a list that shows every song's old and new value before anything is written: *Find and replace* in one field (title, artist, album artist, album or genre; case-insensitive unless *Match case*; or a regular expression where `\1` `\2` in the replacement are the groups), *Number songs* (track numbers 1, 2, 3 … in the order of the list the songs came from, starting again for each album and disc; you can pick the first number) and *Tidy up* (remove extra spaces in the chosen fields, and make the letters Title Case, UPPER or lower; Title Case leaves small words such as "of" and "the" inside the text, and words that already have capitals, such as "DJ", alone; an all-capitals text is lowered first; artist lists such as "A; B" are tidied name by name). Only songs that would change are written. **It changes the tags in your files.**
- **Find covers for the "No cover" list**: the *Find covers…* button on that Library health line asks first, then works through the albums one at a time (the songs of the list are grouped by album). If the files remember a MusicBrainz release it is used; otherwise MusicBrainz is searched for the album title and artist (releases scoring 90 or more, up to three), and the front cover of the first one the Cover Art Archive has is downloaded. Only the album title and artist leave the computer. The picture is **written into the files** of that album's songs that have no cover (songs that have one are left alone). Requests are one second apart; progress, a *Stop* button and a summary (found, none to be found, failed) are on the line; three failed requests in a row end the run. `KAIKU_MUSICBRAINZ_URL` and `KAIKU_COVERART_URL` point it elsewhere.
- **Playlists as files**: *Import playlist* on the Playlists page reads an `.m3u` / `.m3u8` and makes a new playlist (named after `#PLAYLIST:` or the file; an existing name gets " (2)"). Songs are found by their path (relative paths are read from where the file is), then by the end of the path (so a list from another computer or a moved music folder works), then by title and artist from `#EXTINF` (and length within 3 s); songs that are not in the library are listed, not guessed. The download button in a playlist's header exports it (`#EXTM3U`, `#PLAYLIST`, `#EXTINF`, absolute paths).
- **Backup of your data**: *Settings → Backup → Back up* writes one `.json` file with your playlists, hearts (in order), listening history, instrumental marks and smart playlists; songs are named by path, title, artist, album and length. *Restore* shows what it would add and asks first; it finds the songs again the same way as playlist import (so it also works after the music folder moved), **only adds** what is missing (a playlist of the same name and songs, a heart, a play of the same song at the same second, a mark or a smart playlist already there is skipped) and tells how many songs of the file are not in the library. Nothing is removed or changed. Tags and files are not part of it.
- **Playback speed**: the pill at the right of the bar, before the lyrics button (it shows e.g. `1.25×`, highlighted when not 1×) opens a slider from 0.5× to 2× in steps of 0.05, with chips for 0.5, 0.75, 1, 1.25, 1.5 and 2. The pitch is kept (mpv's scaletempo). `Ctrl+Alt+Up` / `Ctrl+Alt+Down` change it by 0.05 and `Ctrl+Alt+0` resets it (all rebindable). It is remembered between sessions, follows the crossfade timing, and MPRIS clients can read and set `Rate`.
- **Forgotten favorites** (Home): songs you hearted or played at least three times but haven't played or hearted for 30 days, most-loved first. A day's pick is shuffled from the top candidates so it changes daily; each card says how long ago you last had it. Clicking a card plays the shelf from there.
- **Mini player**: the button beside the full-screen one (or `Ctrl+Shift+M`, rebindable) swaps the big window for a small frameless one with the cover, title, artist, the lyric line being sung, a seek bar (click or drag), previous / play / next and the time. Drag it anywhere to move it, drag its edges to resize it; *Expand*, `Esc` or closing it brings the big window back. It asks to stay above other windows (pin button, also *Settings → Mini player*); some Wayland compositors ignore that, in which case use a window rule for the title "Kaiku Mini" (Hyprland: `windowrulev2 = float, title:^(Kaiku Mini)$` and `pin`).
- **Recently added**: *Sort → Recently added* orders the Library by when Kaiku first saw each file, newest first (the direction button flips it); songs that arrived together keep their artist / album / track order. Choosing another sort goes back to A–Z.
- **Equalizer**: ten bands (32 Hz – 16 kHz, ±12 dB) and a preamp, opened from *Settings → Equalizer*. Moving any slider switches it on. Twelve built-in presets (Flat, Bass boost, Bass cut, Treble boost, Vocal, Rock, Pop, Jazz, Classical, Electronic, Loudness, Small speakers) and *Save as…* for your own (a built-in name can't be used; saving under an existing name of yours replaces it). The settings and presets are remembered. It is an mpv `lavfi` `equalizer` chain on every playing handle (so it also covers crossfade); the loudest boost is taken off the volume first so boosted songs don't clip, and a flat or switched-off equalizer adds no filter at all.
- **Visualizer styles and colours**: the chart button in the full-screen player (and *Settings → Visualizer*) picks how the spectrum is drawn — Bars (the old look), Mirror, Segments, Caps (falling peak dots), Wave, Mountains — and its colours: Plain (the old white), Cover (taken from the song's cover, so it changes with every song), Aurora, Sunset, Ocean, Neon, Fire, Tokyo. The defaults are the old look; both choices are remembered.
- Keyboard: the defaults are `Space` play/pause, `Ctrl+F` filter the page, `Ctrl+K` search everything, `Ctrl+←/→` previous/next, `Ctrl+Z` undo, `Ctrl+/` the shortcuts page, `Enter` plays the selected row; the page lists the rest.

## Build

Dependencies (Arch): `qt6-base qt6-declarative taglib mpv cmake ninja`

Dependencies (Debian/Ubuntu): `qt6-base-dev qt6-declarative-dev libtag1-dev libmpv-dev libsqlite3-dev libqt6sql6-sqlite qml6-module-qtquick-controls qml6-module-qtquick-layouts qml6-module-qtquick-dialogs qml6-module-qtquick-shapes cmake ninja-build`

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/kaiku --library ~/Music
```

Qt 6.4 or newer. The UI uses the font **Google Sans** (falls back to the default sans if it is not installed); change it in `qml/Theme.qml`.

### Performance

- The visualizer is drawn as scene-graph geometry, so the GPU does the drawing: building a frame takes about 0.2 ms whatever the window size, where painting the same bars on the CPU took 0.4 to 9 ms and then uploaded the whole picture (up to 5 MB) every frame. The look is the same: `ui-gl` (run by `ctest` when `xvfb-run` is installed) compares every style and palette against the old QPainter drawing. Without a GPU scene graph (the software backend) the QPainter drawing is used automatically; `Visualizer { painted: true }` forces it.
- While the full-screen player is fully opened, the sidebar, pages and player bar behind it are not drawn at all.
- CMake now builds `Release` unless you pass a build type (before, a plain `cmake ..` built with no optimisation).
- `KAIKU_BENCH=1 KAIKU_TEST_GL=1 QT_QPA_PLATFORM=xcb xvfb-run ./tests/tst_ui zz_bench_fullPlayerCpu` prints the CPU used per thread (and frames per second) with the full-screen player open.

### Android (work in progress, stage 6)

The first Android builds start, ask for access to your music files, scan and show the library and edit tags, but **cannot play yet**: libmpv is not linked (a stand-in answers instead, and playing a song shows "this build has no audio engine"). Playback, a phone layout and background playback come in the next stages.

You need: Qt for Android (the `android_arm64_v8a` kit) and the same Qt version for the desktop (Arch's `qt6-base` can be the host if the versions match exactly), JDK 17 or newer, the Android SDK with platform and build tools, the NDK that your Qt version names (Qt 6.12: `27.2.12479018`) and `adb`.

```sh
export ANDROID_SDK_ROOT=$HOME/Android/Sdk
export ANDROID_NDK_ROOT=$ANDROID_SDK_ROOT/ndk/27.2.12479018
~/Qt/6.12.0/android_arm64_v8a/bin/qt-cmake -S . -B build-android -G Ninja \
    -DQT_HOST_PATH=/usr \
    -DANDROID_SDK_ROOT=$ANDROID_SDK_ROOT -DANDROID_NDK_ROOT=$ANDROID_NDK_ROOT
cmake --build build-android --target apk
tools/android-install.sh   # signs the APK (Android refuses unsigned ones) and runs adb install -r
```

The release APK that CMake makes is unsigned, which Android won't install; `tools/android-install.sh` makes a signing key once (`~/.config/kaiku/debug.keystore`), aligns and signs the APK and installs it. It needs `keytool` (from the JDK) and the SDK's build-tools.

**The yt-dlp library is not part of the source, so configure downloads it** (once, 40-60 MB, from Maven Central, into
`android/libs`; needs Python 3 and internet). It prints "fetching the yt-dlp library ..." and then "N library file(s) ... go into
the APK". If the download fails (offline, no Python) you get a CMake warning and the app builds without yt-dlp: the Downloads
page then says "yt-dlp is not part of this build (ClassNotFoundException ...)". Fix it by running
`python3 tools/android-fetch-ytdlp.py` yourself and configuring again; `-DKAIKU_FETCH_YTDLP=OFF` turns the automatic download
off. To keep the files outside the project (so an update can never remove them): `python3 tools/android-fetch-ytdlp.py --out
~/.cache/kaiku-android-libs` and add `-DKAIKU_ANDROID_LIBS_DIR=$HOME/.cache/kaiku-android-libs` to the `qt-cmake` line.

**Host Qt:** the desktop Qt used as `QT_HOST_PATH` must be exactly the version of the Android Qt (6.12.1 with 6.12.1). If the
build stops with "no viable conversion from 'QTypeRevision' to 'IsComposite'", they differ: install the matching Android kit
(or add `-DKAIKU_QML_CACHEGEN=OFF`, see Stage 7.11.3). Delete `build-android` whenever you change the Qt kit or `QT_HOST_PATH`.

(Change `6.12.0` to the version you installed; if the host Qt is not in `/usr`, point `QT_HOST_PATH` at it.) TagLib is downloaded and built from source by CMake the first time. A different libmpv can be linked with `-DKAIKU_MPV_LIBRARY=/path/to/libmpv.so`. The desktop-only parts (tray, MPRIS, widgets) are left out on Android.

`-DKAIKU_STUB_MPV=ON -DKAIKU_BUNDLED_TAGLIB=ON` makes a desktop build the same way, which is how the stand-in is tested.

### Android: after reinstalling the OS (or on a new machine)

Install these once; everything else is fetched by the script:

- a **JDK 21** (`jdk21-openjdk` on Arch). Not the newest JDK: Qt's Gradle fails with "Unsupported class file major version"
- **Qt for Android** (`android_arm64_v8a`, same version as the desktop Qt) in `~/Qt`, from the Qt online installer
- the **Android SDK** in `~/Android/Sdk` with a platform, build-tools, platform-tools (`adb`) and NDK `27.2.12479018`
  (Android Studio's SDK Manager or `sdkmanager` can install them)
- `cmake`, `ninja`, `python3`, `unzip`, `curl` and the desktop Qt 6 development packages (host tools)

Then `tools/android-build.sh --check` says what is still missing, and `tools/android-build.sh` does the rest: it picks the
JDK, downloads libmpv and the yt-dlp libraries if they are not there, configures, builds the apk, signs it and
installs it on the connected phone (USB debugging on, `adb devices` shows it).

### Android: playback (stage 6.2)

Kaiku plays through libmpv on Android too. The easiest source is the prebuilt `dev.jdtech.mpv:libmpv`
`.aar` (a zip file) from Maven Central:

1. Download `libmpv-1.0.0.aar` from repo1.maven.org and unzip it somewhere (`unzip libmpv-1.0.0.aar -d libmpv-aar`).
2. Configure with the folder that holds `libmpv.so` and the ffmpeg libraries beside it:

       qt-cmake -S . -B build-android -G Ninja -DQT_HOST_PATH=/usr \
           -DKAIKU_MPV_LIBS_DIR=$PWD/libmpv-aar/jni/arm64-v8a
       cmake --build build-android --target apk
       tools/android-install.sh

   `libplayer.so` is left out on purpose. The folder's `libc++_shared.so` is not bundled by CMake but
   swapped into the APK by `tools/android-install.sh`: libmpv needs a newer libc++ than Qt's own copy has.
3. If something fails, `adb logcat -s kaiku mpv libmpv` (or the whole log) shows why.

### Android: phone layout (stage 6.3)

On Android the interface switches to a phone layout: four tabs along the bottom (Home, Library, Playlists,
Settings), the other pages (Albums, Artists, Favorites, Stats, Downloads, ...) in a sidebar that slides in
from the left (menu button at the top left; swipe it shut again), a one-line player bar above the tabs that
opens the full player, and the full player as three pages: cover, lyrics, queue. The search button filters
the page you are on (on pages that can't be filtered, such as Home, it opens the global search). The system's
Back button closes the drawer or the player, leaves a detail page, goes back to Home and then leaves the app.
A tap on a song plays it; a long press opens its menu (so does the "..." button).

`tests/tst_ui` has a `phone_*` test for this and, with `KAIKU_SHOTS=<folder>`, `zz_phoneShots` writes a
picture of every page at 411 x 890.

### Android: media controls (stage 6.4)

While a song plays Kaiku runs a foreground service (type *media playback*), so playback goes on with the screen
off or another app in front. It shows the usual media notification (cover, title, artist, previous / play-pause /
next), the lock-screen controls and the headphone / Bluetooth buttons, all through a `MediaSession`. Playback
pauses when headphones are unplugged and when a call or another app takes the audio focus (and carries on after
a short interruption). On Android 13+ Kaiku asks once for the notification permission; without it the controls
are missing but the music still plays. Qt freezes its event loop when the activity is stopped, so the generated manifest sets
`android.app.background_running` to `true` (next song, the notification buttons and audio focus need the loop). Closing the app (swiping it out
of the recent apps, or leaving it with Back) stops the music and ends the process. Dismissing the notification while paused hides the controls.

The logic lives in `src/MediaControls.*` (the same code runs on the desktop in `tst_core`, with a fake sink);
`src/AndroidMedia.cpp` is the JNI side and `android/src/org/kaiku/MediaBridge.java` + `MediaService.java` are the
service. CMake copies the Java files and adds the `<service>` to the manifest. On Android this replaces MPRIS.

### Android: landscape, system bars and swipe-down (stage 6.5)

- **Landscape**: held sideways, the four tabs become a rail down the left edge (the height is what is scarce),
  the player bar and the pages sit beside it, the album / artist header, the tag editor and the settings rows put
  the cover or the text beside each other (they stack only where the window is narrower than 600 px), and the
  full player uses the desktop arrangement (cover on the left, lyrics or the queue on the right).
- **System bars**: `Platform` reports the parts of the window the system covers (`safeTop`, `safeBottom`,
  `safeLeft`, `safeRight`; Qt 6.9+'s `QWindow::safeAreaMargins`, zero on older Qt and on the desktop). The
  header starts below the status bar, the navigation and the full player's controls keep clear of the gesture
  bar (their colour still reaches the edge), and a cut-out at the side is avoided in landscape.
- **Swipe down** on the full player (a finger only) follows the finger and closes it past about a fifth of the
  height; shorter, it springs back. The lyrics and the queue keep their own scrolling, and the sliders their drags.

`zz_landscapeShots` (`KAIKU_SHOTS=<folder>`) writes pictures of the landscape pages and of the pretended
system bars; `phone_safeArea*`, `phone_landscape*` and `phone_swiping*` in `tests/tst_ui` cover the rest.

### Android: notification extras (stage 6.7)

- The media notification has shuffle and repeat (off / all / one) next to previous, play/pause and next; the
  compact view shows the middle three. They change the player like the in-app buttons and the notification shows
  the state at once (dim icon = off, bright icon with a dot = on).
- Shuffle and repeat are also custom actions of the media session: Android 13+ (and Samsung's lock screen) build
  their player from the session, not from the notification's buttons, and put the two in the free slots left and
  right of previous / play / next. The cover is also set as the session's ART and the notification's large icon.
  The log line `media: cover WxH (decoded …)` shows the size of the picture the file really has.
- The cover in the notification and on the lock screen is scaled down smoothly in steps to the size it is shown
  at, instead of leaving the system to shrink the full-size picture with a cheap filter.

### Desktop: folder tree, notifications, drag and drop, Open with (stage 7.1)

- **Folder tree.** On the desktop the Library's Folders view has the folders as a tree on the left (the library folder open
  at the top, an arrow to open the folders in a folder, the number of songs in and below each) and, on the right, the
  songs of the chosen folder *and the folders below it*, with Play all, Shuffle and the "…" collection menu above them.
  A phone still drills down one folder at a time (`SongsPage.qml`, `FolderTree.qml`; `Library::openFolder(dir, recursive)`).
- **Now playing notification.** A desktop notification (the cover, title, artist — album) when a song starts, through the
  freedesktop notification service; a song skipped through quickly gets none; one notice replaces the one before.
  Settings, Window: on/off, and "Only when Kaiku is not in front" (on by default). (`TrackNotifier`)
- **Drag and drop.** Drop songs or folders from the file manager on the window: they go to the end of the queue and start
  by themselves when nothing plays. A folder is searched for songs. (`DropArea` in `Main.qml`, `FileOpener`)
- **Open with Kaiku.** `kaiku file-or-folder…` plays them now. The desktop file lists the audio types (`MimeType`) and
  `Exec=kaiku %F`, so the file manager offers Kaiku. Only one Kaiku runs per user: a second one hands its files to the
  first, which plays them and comes to the front (`SingleInstance`; `--data-dir`, `--scan-only` and `--screenshot` runs
  stay on their own). A file that is in the library is the library's own song; any other file is read for its tags and
  plays as a song of the moment (negative id, not added to the library, no hearts or counts).

### Android: status bar and rotation, second try (stage 6.12)

The theme alone changed neither. The window now asks Qt for `Qt.ExpandedClientAreaHint` on Android, so that on
Android 14 it reaches under the status bar and the navigation bar as it already did on 15 and 16 (the bars then show
the app's colour, and the safe-area code is the same one). Turning the screen uses the cross-fade rotation animation
(`WindowManager.LayoutParams.rotationAnimation`) instead of the default one, which shows a black surface for a moment.
The bars use the app's own colours (Theme.bg for the status bar, Theme.surface for the navigation bar): the first try used the
surface colour for both and the status bar came out a shade lighter than the page.

### Android: scrolling menu, no black flash, status bar colour (stage 6.11)

The sheet's swipe-down only takes a drag that starts in its top strip (grab handle and header); the swipe handler had
been taking the drags meant for the entry list, so a long menu (a phone on its side) could not be scrolled.
`android/res/values/themes.xml` gives the app a theme (`KaikuTheme`, put into the manifest by CMake) whose window,
status bar and navigation bar are the app's dark colour: nothing flashes black while the screen turns, and Android 14
(which does not draw the app under the bars) gets a status bar in the app's colour. `Platform::setWindow` sets the same
colours at run time as well.

### Android: yt-dlp downloads (stage 7.6)

The Downloads page works on Android too. There is no `yt-dlp` program to start on a phone, so Kaiku uses the
[youtubedl-android](https://github.com/yausername/youtubedl-android) library, which carries Python, yt-dlp and
ffmpeg inside the APK (about 40-60 MB more for arm64). The page, the options (format, tags, thumbnail, folder) and the
list are the same as on the desktop; the folder picker answers with a `content://` link that Kaiku turns into the
real path (the app already has "all files" access). Because sites change all the time, the page has an
**Update yt-dlp** button that fetches the newest release; if a download that used to work stops, try that first.

To build it in:

1. (Configure does this for you when `android/libs` is empty.) `tools/android-fetch-ytdlp.py` downloads the library (`io.github.junkfood02.youtubedl-android:library` and
   `:ffmpeg`, 0.18.1 by default; `--version` picks another) and what they depend on from Maven Central into
   `android/libs/` (Qt's Gradle takes every `.aar` / `.jar` from there).
2. Run the `qt-cmake` configure step again and build the apk as before. CMake says how many library files it found.
   Without them the app still builds and the Downloads page says that yt-dlp is not part of this build.
3. `adb logcat -s Kaiku` shows the `ytdlp:` lines (library found / missing, init, failures).

yt-dlp needs its native libraries unpacked to disk when the app is installed; `CMakeLists.txt` asks for that with
Qt's `QT_ANDROID_LEGACY_PACKAGING` target property (`android-legacy-packaging` in the deployment settings json,
`legacyPackaging=true` in `android-build/gradle.properties`). The apk gets a little bigger because of it.

If the build stops with "Duplicate class ..." for an androidx or Kotlin class, delete that library's file from
`android/libs`; if the Downloads page instead says yt-dlp "could not start" with a `NoClassDefFoundError` naming
`kotlin...` or `androidx...`, run the script again with `--keep-androidx`.

The Java side (`android/src/org/kaiku/YtDlp.java`) reaches the library by reflection, so it adapts to small
differences between versions; `src/YtDlpAndroid.cpp` is the JNI half, and `Downloader` talks to it through the
`DownloadRunner` interface (`tests/tst_downloads.cpp` runs the whole download flow against a fake runner).

### Stage 8.2: Word-synced lyrics, romaji by dictionary, lyrics search, single days

- **Single days.** `yearInReview(year, month, day)`; `days` still describes the whole month. Clicking a day bar opens it.
- **Word times** (`src/WordSync.cpp`, `qml/LyricsEditor.qml`). `LyricsController::sync()` holds the lyrics being edited
  as lines cut into words (`Romanizer::pieces()`: at spaces, Japanese by the dictionary, Chinese by the character) with
  a cursor. `tap()` times a word and moves on. The Lines tab edits the same lyrics as text; `setText()` matches the
  lines and keeps their word times (moved along when a line's stamp moved). `beginEdit()` remembers the song, so saving
  writes to the right one even when the next song has started. Lines without a time among timed ones are now refused with
  a message; before, they were dropped without a word. Times come from `Player::exactPosition()`, not the 100 ms poll.
- **Submitting** adds `lyricsfile` to LRCLIB's `/publish` when words have times; the server then ignores `plainLyrics`
  and `syncedLyrics` and stores the file as it is, so it is parsed once here first.
- **Romaji.** `Romanizer.cpp` now cuts Japanese like MeCab does: a lattice of all IPADIC words in a run of kana and
  kanji, cheapest path by word cost + class connection cost. `joinsPrevious()` decides which pieces are written together
  (verb + ending). The tables are 4 MB in the app and about 15 MB in memory once a Japanese song plays; a line takes
  about 30 microseconds. pykakasi's dictionary only fills in single kanji IPADIC lacks. Corrections are in
  `<data>/romanization.json` (`words` for every song, `lines` for one line).
- **Lyrics search** (`src/LyricsIndex.cpp`). Reads the lyrics of all songs in the background when the search box opens
  (own files, tags, LRCLIB cache; nothing is downloaded), keeps them in `<data>/lyrics-index.dat`, and only rereads what
  changed. Latin spellings are compared without spaces and long vowels.

### Stage 8.1: Singles, month view, autoplay, album banner

- **Singles.** A release with one song in the library is a single (`Album::single()`, no tag needed). `AlbumModel::kind`
  filters all / albums / singles and is remembered; `artistInfo` and `stats()` count the two separately.
- **Month view.** `Library::yearInReview(year, month)` limits everything to one month and adds `days` (plays per day).
  `months` and `topMonth` always describe the whole year, so the month chart stays usable for moving around.
- **Autoplay** (`src/Autoplay.cpp`). While the last song of the queue plays and repeat is off, one fitting library song
  is added, and never more than one, so songs queued by hand come right after it. The score is made of artist, genre,
  album, year and what was played within 30 minutes of the last songs before; the pick is a weighted draw from the
  best twelve. Songs taken out of the queue again are not suggested a second time.
- **Album banner.** The cover image provider understands `sq=1` (cut to the middle square) and `fade=0..1` (the left
  part fades in), so the banner shows the sharp square cover melting into its own blurred copy without a shader.

### Stage 7.14.1: One workflow, nightly releases

The three workflows are now one, `.github/workflows/build.yml`, with a job each for the desktop build and tests, the
Flatpak and the Android APK (which now builds on every push, not only for tags). A fourth job runs only when all
three passed: on `main` it replaces the "Nightly" pre-release (tag `nightly`) with the new Flatpak and APK, on a
version tag it makes that release. Releases are made with the `gh` command, not a third-party action.

### Stage 7.14: Romanized lyrics

Lyrics in other scripts get their Latin spelling under each line, in the lyrics panel and the full-screen player (on
by default; "Show in Latin letters" in the lyrics panel, or Settings → Lyrics). `src/Romanizer.cpp`:

- **Japanese**: kana to Hepburn romaji (small kana, っ, ー, ん'), kanji from pykakasi's 270 000-word dictionary
  (longest match wins; word endings after a verb or adjective stem stay with it: 聞こえる kikoeru), a space between
  words, and the particles は/へ/を said wa/e/o. Common lyric words have their everyday reading (君 kimi, not kun).
- **Chinese** (a song with Chinese characters and no kana): pinyin with tone marks, one per character.
- **Korean**: Revised Romanization, with a final consonant carried to a following vowel (한국어 hangugeo).
- **Cyrillic**: Russian, Ukrainian and Belarusian letters.

The tables (2 MB, `data/romanize/*.qz`, built into the app) are packed text searched in place, about 8 MB in memory,
loaded the first time a Japanese song needs them. `kaiku --ctl lyrics` adds `roman` to each line, and `status` has
`lyricRoman`. Limits: it reads words, not sentences, so a kanji with several readings sometimes gets the wrong one,
and hiragana-only stretches are not split into words.

### Stage 7.13.4: Fixes found by GitHub Actions

- Favorites hearted within the same second came out in track-id order instead of newest first (the database keeps
  seconds). They now keep the order they were added in (database schema 9 adds a counter).
- The artist line ("A, B, C, D…") could leave names out without any "…", when only the ", " after the last whole
  name did not fit or the room left was too small for the next name. It now always ends in a cut name.
- The queue panel's header was wider than the panel: its close button stuck out past the panel's edge (cut off),
  and with larger fonts past the window's edge, where it could not be clicked. The header now stays inside the panel,
  and "Clear" shows just the bin when the word does not fit (7.13.6).
- Tests click a button only once it has stopped moving (panels sliding in), and the GPU visualizer test no longer
  picks up `QT_QUICK_BACKEND=software` from the shell.

### Stage 7.12: Discord presence on every client, no setup

- **Every running Discord client gets it.** Each client (official, Vesktop, Legcord, Flatpak/Snap) opens its own socket;
  Kaiku used to talk only to the first one it found, which is why it seemed hit or miss with two clients open. Now it
  connects to all of them, and finds a client started later within 15 seconds. The settings line lists the accounts
  ("Connected to Discord as A, B").
- **No Application ID to enter.** Kaiku comes with its own Discord application (set at build time with
  `-DKAIKU_DISCORD_APP_ID=...`, default Kaiku's). The setting is now "Own application (optional)": leave it empty, or
  put in another application's ID to show it under that one.

### Stage 7.11.8: more detail in the Discord log

`QT_LOGGING_RULES="kaiku.discord=true"` now prints the whole activity Kaiku sends and what Discord answers back (the activity
it stored), and `KAIKU_DISCORD_PLAIN=1` sends a bare activity (no artist-beside-the-name setting, no cover link) to find out
whether a Discord client dislikes one of those fields.

### Stage 7.11.7: Discord presence that sometimes did not show up

Nothing about the Discord code had changed since 7.11, but reading it again turned up three weak spots that fit "works, then
doesn't":

- Discord can accept the connection and not answer (it is still starting, or a second program such as a bridge listens
  on the same socket). Kaiku then waited for ever. Now it gives up after 6 seconds, says so in the settings line and
  looks again every 15 seconds.
- When Discord refused one update (it does when updates come too fast) Kaiku counted it as shown and never sent it
  again. Now it forgets it and sends it again after 15 seconds. An update is only counted as shown when it really
  went out; a connection that turns out to be gone is noticed at once.
- Quitting Kaiku while connected could crash (the Discord socket was closed after the things its handlers use were gone).
  Fixed; the presence is also taken down when Kaiku quits.

If it still misses: the line under "Show what I'm listening to" in Settings → Discord says what is going on, and
`QT_LOGGING_RULES="kaiku.discord=true" kaiku` prints every step (connect, handshake, each update, what Discord answered).

### Stage 7.11.4: Build warnings

The unused `this` capture in two MusicBrainz lambdas is gone, and `tools/android-install.sh` no longer shows the JDK's
"restricted method" warning from `apksigner` (real signing errors still show). The remaining Android warnings are Android's
own deprecation notices (`stopForeground`, `setRemoteAdapter`), harmless on the supported versions.

### Stage 7.11.3: Android build error "no viable conversion from 'QTypeRevision' to 'IsComposite'"

That error (in the `build-android/.rcc/qmlcache/*.cpp` files) means the **host** Qt (the one `QT_HOST_PATH` points at, e.g.
Arch's `/usr`) is not exactly the same version as the Android Qt (6.12.0): the host's `qmlcachegen` writes C++ for its own
version's headers. Two ways out:

1. Make them match: install the desktop kit of the same version (Qt Maintenance Tool → Qt 6.12.0 → *Desktop*) and use
   `-DQT_HOST_PATH=$HOME/Qt/6.12.0/gcc_64`. Check what `/usr` has with `/usr/lib/qt6/bin/qmake -query QT_VERSION`.
2. Or skip the ahead-of-time QML compile: add `-DKAIKU_QML_CACHEGEN=OFF` to the `qt-cmake` line (and delete `build-android`
   or run `cmake -S . -B build-android -DKAIKU_QML_CACHEGEN=OFF` again). The QML is then compiled when the app starts, so
   the first start is a little slower; everything else is the same. (The same option works for desktop builds.)

### Stage 7.11.2: Match on MusicBrainz no longer clicks through

Choosing a release in the "Match on MusicBrainz" window also pressed whatever was behind it (a song started playing). The
result rows used a TapHandler, which lets the click carry on to the page underneath; they are a MouseArea now, like the
other popups. A test covers it.

### Stage 7.11: Discord presence stays when paused, artist beside the name, themed hover labels

- **Paused songs stay on your Discord profile**: the artist line reads "Artist · Paused" and the progress bar (which would
  keep running) is left out. Resuming brings the bar back. Stopping, or switching the setting off, still removes it.
- **The artist shows beside your name** in the member list ("Artist" instead of "Kaiku") through Discord's
  `status_display_type`. The profile card still says "Listening to Kaiku" in its heading.
- **Sidebar hover labels** (collapsed sidebar and the logo) now use the app's colours instead of the stock pale box (7.11.1: the first version showed the box without its text).

### Stage 7.10: Discord Rich Presence (desktop)

Settings → Discord → "Show what I'm listening to" puts **Listening to Kaiku** on your Discord profile: the song, the artist,
the album on hover and a progress bar. It talks to the running Discord (also Vesktop and Legcord, which offer the same local
socket; Flatpak and Snap Discord are found too) and nothing else leaves your computer. Off by default; paused or stopped
songs take it down again.

(Since 7.12 Kaiku comes with its own application and nothing below is needed; it is how that application is set up, and
how to make your own if you want to show it under another name.) Discord shows a presence under an *application*:

1. discord.com/developers → New Application → name it **Kaiku** (this name is what "Listening to ..." shows).
2. Copy its **Application ID** into Settings → Discord → Application ID.
3. For the picture: Rich Presence → Art Assets → upload `data/icons/kaiku-discord.png` and name it `kaiku`.

Covers: Discord can only show pictures it can fetch itself, so your local cover files cannot be sent. Songs tagged with a
MusicBrainz release show their cover from the Cover Art Archive (switch off with "Show the album cover"); all others show
the `kaiku` picture. The settings line says what is going on ("Waiting for Discord", "Connected to Discord as ...").

### Stage 7.9: Cover-coloured theme, new logo, collapsible sidebar, more `--ctl`

- **Colours follow the cover** (Settings → Appearance, on by default): the accent colours (selected entries, buttons,
  sliders, highlights) take their hue from the cover of the playing song and fade over half a second when the song
  changes. Grey or very dark covers, and songs without a cover, keep the Tokyo Night blue. Android notification and
  home-screen widgets are not themed, only the app itself.
- **New logo in the sidebar**: the app icon replaces the old glyph next to "Kaiku".
- **Collapsible sidebar (desktop)**: click the logo and the sidebar shrinks to icons only (hover shows the name);
  click again to open it. Remembered between runs.
- **More `kaiku --ctl`**:

      kaiku --ctl queue                    the queue as JSON: position, length, tracks[{index,id,title,artist,album,duration,current}]
      kaiku --ctl search <text> [--limit n]
      kaiku --ctl play [--song|--album|--artist|--playlist] <name or file>    (plain `play` resumes)
      kaiku --ctl enqueue ...  /  playnext ...                same arguments, add to the end / after the current song
      kaiku --ctl jump <n>   remove <n>   clearqueue   shuffleall
      kaiku --ctl mute [on|off|toggle]    speed <0.25-4>
      kaiku --ctl watch queue              prints the queue again whenever it changes

  Without `--song/--album/...` Kaiku guesses: an exact playlist, album or artist name wins, else it plays matching songs.
  `status` now also reports `speed`.

### Stage 7.8: Submit lyrics to LRCLIB

The lyrics panel has a **Submit to LRCLIB** button for songs whose lyrics are their own (a `.lrc`, a Lyricsfile or the
tags: written or timed in Kaiku's lyrics editor, say). Lyrics that came from LRCLIB have no button, since they are
already there. It asks first: the song's title, first artist, album and length and whether the lyrics are synced or
plain are shown, since an upload is public and cannot be edited or removed from Kaiku.

How it works (LRCLIB's publish API): Kaiku asks `POST /api/request-challenge` for a challenge, finds a number whose
SHA-256 together with the challenge's prefix is below its target (a few seconds of work on a background thread, a bit
longer on a phone), then `POST /api/publish` with the header `X-Publish-Token: <prefix>:<number>` and
`{trackName, artistName, albumName, duration, plainLyrics, syncedLyrics}`. The result (or what LRCLIB answered, for
example too many uploads) is shown next to the button. Needs a title, an artist and a length of at least a second.
Word timings of a Lyricsfile are not sent (only the lines). Tested against a fake server; the real lrclib.net could not
be reached from where Kaiku is built, so the first real upload is the real test.

### Stage 7.7: Quickshell control, A-Z strip, headphones, queue widget, playlist menu

**Desktop: `kaiku --ctl`** controls the running Kaiku from a terminal, a key binding or a Quickshell bar (it talks to the
same per-user socket "Open with Kaiku" uses; MPRIS is still there for everything standard):

    kaiku --ctl status                 one line of JSON: title, artist, album, cover (a file path), position, duration,
                                       favorite, volume, shuffle, repeat, and "lyric" (the line being sung)
    kaiku --ctl lyric                  just that line (empty when there is none)
    kaiku --ctl lyrics                 ALL the lyrics as JSON: {"source","status","synced","wordSynced","lines":[{"t":ms,"text",
                                       "words":[{"t":ms,"text"}]}]}. "source" is "lyricsfile" for a .lyricsfile.yaml next to the
                                       song, whose word timings come through in "words" (karaoke-style highlighting)
    kaiku --ctl lyrics lrc|lyricsfile  the same lyrics as LRC or Lyricsfile text, as they would be saved
    kaiku --ctl watch [status|lyric|lyrics]   keeps running and prints a line at every change (no polling);
                                       "lyrics" prints the whole JSON again whenever other lyrics are loaded
                                       (a new song, a fetch finishing, an edit). Combine with "status" (it has
                                       position, lyricIndex and lyricWord) to highlight the line and word.
    kaiku --ctl play|pause|toggle|stop|next|prev
    kaiku --ctl seek +10 | -10 | 30    volume +5 | -5 | 50     shuffle [on|off|toggle]
    kaiku --ctl repeat [off|all|one|cycle]     favorite [on|off|toggle]     show | hide | quit

When Kaiku is not running, `status` prints `{"running":false}` and `lyric` an empty line (so a bar can poll
safely); the other commands exit with code 2. Sample for a Quickshell bar:

    import Quickshell
    import Quickshell.Io
    import QtQuick

    Scope {
        property string lyric: ""
        property var song: ({})
        Process {
            running: true
            command: ["kaiku", "--ctl", "watch", "status"]
            stdout: SplitParser { onRead: line => { try { song = JSON.parse(line); lyric = song.lyric || "" } catch (e) {} } }
        }
        // song.title, song.artist, song.cover, song.playing, song.position ... ; to act:
        //   Quickshell.execDetached(["kaiku", "--ctl", "toggle"])
    }

Note: `watch` is restarted by Quickshell if Kaiku was not running at that moment (it exits with the connection).
Not tested against a real Quickshell here; the commands themselves were tested against a running Kaiku.

**Android**
- *A-Z strip* on Songs, Albums and Artists: drag along the right edge to jump to a letter.
- *Resume when headphones or Bluetooth connect* (Settings; on by default): if the music stopped because the headphones
  went away in the last 10 minutes, it continues when a headset connects. Untested on a device.
- *Queue widget* ("Kaiku queue", 4x4, resizable): looks like the full-screen player's queue (dark, see-through panel):
  the playing song highlighted, then the songs that come next with thumbnail, artist under the title and the length at
  the end (a scrolling list of up to 20 songs, so a taller widget shows more and a short one scrolls; tap a song to play it), and previous / play-pause / next.
- *Full-screen queue*: the highlight of the playing song no longer sticks out past the sheet on a phone (the list was
  widened to the header's width; the Clear button is just the bin on a narrow screen).
- *Playlist page*: Save, Edit and Delete moved into the "..." menu; Delete is last. The desktop layout is unchanged.

### Year in review (stage 7.5)

A page for each year you have listened (sidebar: "Year in review"; on a phone it is in the sidebar too), built from
the listens Kaiku has recorded (`Library::yearInReview`, local time):

- how long you listened (days / hours / minutes) with the number of plays, different songs and artists;
- tiles: songs discovered (first heard that year), the longest run of days in a row with music and how many days had
  any, the busiest day, the favourite hour, the busiest month, the top genre (from the tags), the first song of the year;
- a month by month chart with the busiest month marked;
- songs, artists and albums of the year (top 5 each; a click plays the song or opens the artist or album).

The arrows beside the year step between years that have listens (a year with none shows an empty page). Only listens
count that Kaiku recorded, so the first year starts when you started using it, and plays of songs that have since left
the library are left out.

### Android: home-screen widget (stage 7.4)

Add it from the launcher's widget list ("Kaiku", 4×2, resizable). It shows the cover, the title and the artist,
with previous, play/pause and next, over the cover blurred and darkened as the background (drawn for the widget's
size and with rounded corners, by `KaikuWidget.backdrop`; the cover is rounded the same way). A tap anywhere that is
not a button opens Kaiku. It follows the same state as the media notification (`MediaBridge`), so it
changes with the song and when playback is paused, and its buttons go through the same path as the notification's
buttons. Tapping the cover or the text opens Kaiku. With "Show lyrics on the widget" on (Settings, Android, off by default) the line being sung shows between the artist
and the buttons for songs with synced lyrics (`WidgetLyrics` tells `MediaBridge.setLyric` when the line changes; the
widget cannot scroll, it swaps the line). Without lyrics, the text and buttons sit together in the middle.
When Kaiku is not running, "Nothing playing" shows and a button
starts the app (nothing is there to obey it yet). `KaikuWidget.java`, `res/layout/kaiku_widget.xml`,
`res/xml/kaiku_widget_info.xml`, and a `<receiver>` in the manifest.

A widget layout may only use views RemoteViews allows (no plain `View`: it made the first 7.4.1 "adding the widget failed").

Not run on a phone, and not even compiled here (no Android SDK in the test environment): the Java was only checked
for syntax. If the build complains, send me the message; if the widget is missing from the list or shows
nothing, `adb logcat | grep -i kaiku` shows "widget:" lines.

### Android: Open with Kaiku and Share (stage 7.3)

**Open with Kaiku.** Kaiku is now offered for audio files in file managers, chats and browser downloads. The
system hands over `content://` links that neither TagLib nor mpv can open, so `ExternalOpen` copies the file into
the app's cache (under the name the other app shows; with no usable name the kind is told from the sound) and
plays it like a file opened on the desktop (on Android the copy is made by `OpenWith.java` through the system's
ContentResolver, which gives the file's name and type; a copy whose kind is still unknown gets it from the sound): it plays now, is not added to the library, and the copies are removed
at the next start. Links that arrive together (several songs) play as one lot. If the file cannot be read, the
"no songs found" message shows. Manifest: a VIEW intent filter for `audio/*` on `content:` and `file:`.

**Share.** On a phone, a song's menu has "Share…" (for an album, artist or playlist: all its songs), and the
selection bar has a share button. It opens the system's share sheet with the song files. The other app reads them
through `org.kaiku.ShareProvider` (not exported; only audio files, read-only, only through the grant that comes
with the share). No library or extra dependency needed.

Neither could be run on a phone here: the tests cover the copy step, and that the menu and the bar hand the right
files to `Platform::shareFiles`. The Java and the manifest entries are untested until they are built for Android.
If "Open with" does not start Kaiku, the first things to check are the manifest in
`build/android-package/AndroidManifest.xml` (the intent filter and the provider) and `adb logcat -s Kaiku`.

### Android: re-scan, selecting songs, swiping rows (stage 7.2)

**Re-scan.** Android does not tell an app when files appear in `/sdcard` (inotify does not work there), so with
"Watch folders for changes" on, Kaiku looks again by itself: when you come back to it (at most every 20 seconds)
and every 3 minutes while it is open. It only rescans when the library is not already being scanned. (`AutoRescan`.)

**Selecting songs (phone).** A long press on a song starts a selection (the "…" button still opens the menu). Tap
songs to add or remove them, the bar across the top shows the count and has: select all, play next, add to queue,
add to a playlist, heart. Back or the X ends it, and so does changing page. Not in the queue.

**Swiping a row (phone).** A swipe to the right puts the song in the queue, to the left hearts it (or takes the
heart off); a message says what happened. A short swipe springs back. Only a finger does this, a mouse still drags.

While the phone's sidebar is open, the songs behind it ignore swipes and long presses.

None of the Android-only parts could be tried on a phone here; the tests run the same QML with a pretend phone
and a simulated touch screen. Known: with Qt 6.4's software renderer (the tests) any change to the favorites
followed by a resize of the window to the desktop layout crashes in Qt's layout code. It does the same in stage
7.1, so the heart-swipe test runs last and leaves the window phone-sized.

### Android: the track menu is a bottom sheet (stage 6.9)

On the phone the "…" menu (and the playlist chooser) slides up from the bottom edge like Spotify's: full width,
round top corners, the window dimmed behind, a header with the cover, title and artist (or album/playlist), the
entries bigger for a finger, scrolling when they do not fit, clear of the gesture bar. Back and a tap outside close
it. On the desktop it is still the small floating menu (`SheetPopup.qml` is both). The full-screen player has no
volume button or slider on the phone (the hardware keys do that).
The sheet eases up from the bottom edge (it slides and fades in over a third of a second) and goes back down the same
way. Swiping it down, by the header or the grab handle, puts it away: pulled past a third of its height or flicked it
goes, otherwise it springs back. (The list in the sheet scrolls by itself, it does not drag the sheet.)
An album with a long list of artists no longer makes the page's header (and the Play and Shuffle buttons) wider than
the screen: the text column, the Play row and the artist line have a largest width, and the artist names leave room
for the year and song count.
Qt 6.4's software renderer crashed now and then when the popup's width was a binding on the window's width, or
when its entries sat in a clipping Flickable that did not need to scroll; the width is set when the sheet opens
or the window changes, and the Flickable only clips on the phone.

### Android: Back minimizes (stage 6.8)

Back at the first page (nothing left to go back to) puts the app away with `moveTaskToBack` instead of closing it,
so the music goes on. Swiping Kaiku out of the recent apps still quits it. Back is taken both as the Back key
(a `Shortcut`, which Qt Android delivers) and as the window's close request; both do one step back first. The log
lines `Kaiku back: …` and `Kaiku safe area: …` (logcat, tag `qml`) show what the system sent and the sizes of its bars.
The header (48) and the bottom bar (56 + gesture inset) are a little lower than in 6.7. On Qt 6.9+ the
ApplicationWindow already keeps its content item clear of the system bars; `Main.qml` subtracts that
(`padTop` ...) from the safe area before the pages add their own room, so it is not left twice (the drawer, which
covers the whole window, uses the raw values). The colour of the bottom bar goes on down under the gesture bar.

### Android: polish (stage 6.6)

- The bottom bar keeps its colour after rotating (its hairline used to fill the whole bar).
- The sidebar scrolls when the window is too low for every entry.
- In the search box, Enter (the keyboard's "Done") only puts the keyboard away, and a tap anywhere else does too.
  A touch anywhere else does too: `Platform` watches every press in the window (`pressedAt`), so it works whatever the touched item does with the touch.
- The app is called "Kaiku" under its icon, and the phone's settings leave out the desktop-only options (keyboard shortcuts, mini player, tray and window).
- Kaiku has its own icon: the six coloured bars (`data/icons/kaiku.svg`, also drawn in code by `Tray::appIcon` for
  the window), five light bars for the system tray (`Tray::trayIcon`), and on Android an adaptive launcher icon
  (`android/res/mipmap-anydpi`: dark background, coloured bars, monochrome layer for themed icons).

### Installing and packaging

`sudo cmake --install build --prefix /usr/local` installs the binary, the icon (`kaiku`), the desktop entry and the AppStream metadata, so Kaiku shows up in your launcher.

- **Arch**: `packaging/arch/PKGBUILD` builds a package from a tarball of this folder (`tar czf kaiku.tar.gz -C .. kaiku`, put it next to the PKGBUILD, `makepkg -si`). Optional dependencies: `yt-dlp`, `ffmpeg`, `chromaprint`.
- **Debian / Ubuntu**: `cpack -G DEB` in the build folder makes `kaiku_<version>_<arch>.deb` with the Qt QML modules as dependencies. It is built against the libraries on the machine that makes it (Ubuntu 24.04 / Debian 13 or newer).
- `cpack -G TGZ` makes a plain tarball of the installed files.

## Errors

Things that go wrong are shown as a red-edged toast above the player bar instead of failing silently: a song that can't be played (missing file or a format mpv can't open, with a *Next* button), a "folder" that is really a file, and a download that fails while you are on another page (with a *Show* button that opens Downloads). The same message coming again and again (a run of missing files) is counted, "(×3)", instead of piling up.

## Command line

```
kaiku [--library DIR]...     add folders to the library (remembered)
      [--data-dir DIR]       where library.db lives (default ~/.local/share/kaiku)
      [--scan-only]          index the library, print a summary, exit
      [--play-row N]         start playing row N on launch
      [--size WxH]           initial window size
      [--debug-wheel]        print what each scroll event looks like (for scroll-speed problems)
      [--page NAME]          open a page: songs albums artists playlists album artist playlist, queue or lyrics (opens that panel)
      [--screenshot FILE]    render the window to FILE and exit (for testing)
```

## Tests

The tests need real audio files, so a generator makes a small tagged library (Opus with embedded art, M4A, MP3, an untagged Opus with a `Cover.JPG` next to it, two albums with the same title by different artists, and a compilation without album artist):

```sh
pip install mutagen          # and ffmpeg with libopus, aac, libmp3lame
tools/make-test-library.py /tmp/kaiku-testlib
KAIKU_TEST_LIBRARY=/tmp/kaiku-testlib dbus-run-session -- ctest --test-dir build --output-on-failure
```

`tst_ui` is started through `tests/run-ui.sh`: Qt 6.4's software Shape renderer, the only one the offscreen test setup has, now and then dies with a signal while icons are drawn (the app itself uses the GPU renderers). A run that dies that way is repeated, up to three times; a test that really fails is not.

`tst_core` covers the scanner (incremental, id stability, deletions, missing folders), tags and covers for every format, search, gapless advance / repeat / shuffle / end of queue (using mpv's null audio output), and the MPRIS interface over a real session bus. The MPRIS test needs `gdbus` and is skipped without a session bus.

`tst_ui` loads the real `Main.qml` in an offscreen window and drives it with synthetic mouse and wheel events. Stage 2 flows: sidebar navigation, opening and playing albums and artists, back navigation, per-page search, the song menu (play next, add to queue, go to album), creating a playlist from the menu, adding, reordering, removing and deleting, and the queue (click to jump, remove, clear). From stage 1: single click plays a song, clicks and scrolling over the player bar do not reach the list behind it, every control on the bar still works (play, next/previous, shuffle, repeat, both sliders), and the list scrolls the expected distance per wheel notch and stops at both ends.

## Layout

```
src/Scanner, Database      library indexing (own thread, own SQLite connection, WAL)
src/TagReader, CoverCache  TagLib access, cover extraction / export for MPRIS
src/CoverProvider          image://cover/<trackId>?r=<corner radius> for QML
src/Library, TrackModel    what QML sees: folders, scan state, searchable track list, detail pages, playlists
src/Downloader              yt-dlp downloads: the list model, the options, running and parsing yt-dlp
src/LibraryFolders         folder view (entries, breadcrumbs, the songs of one folder)
src/LibraryStats, PlayTracker  plays, the stats numbers and the rules for when a listen counts
src/LibraryModels          album / artist / playlist models and the grouping rules
src/Player                 queue + libmpv, gapless via a prepared "next" playlist entry
src/Mpris                  D-Bus service
qml/                       Theme (singleton), Main (navigation), Sidebar, *Page, TrackList, TrackMenu, AppDialog, PlayerBar, ...
tests/tst_core.cpp         the suite above
```

## Known limits

- The tag editor writes into the original files; there is no undo. Files that are read-only, or formats TagLib cannot hold pictures in (WAV, for instance), are reported and skipped.
- Cover changes on a *playing* file take effect in the library at once; mpv keeps playing the file it already opened.
- Albums and artists cannot be dragged as a whole, only single songs (use *Add to playlist* / *Add to queue* for those).
- Albums without tags are grouped by their folder.
- Search is not available on the Playlists page, nor inside a playlist.
- Changes inside an existing file (not adding, removing or renaming) are only noticed on a manual scan.
- Tabular (fixed-width) digits for the time labels need Qt 6.6+ and are not used.
- In windows narrower than about 1000 px the volume slider is hidden (the mute button stays) to keep the bar from overflowing.

`tst_core` also checks the play counting rules (with and without a real player) and the stats numbers; `tst_ui` opens the Stats page, the View All lists and the clicks on them. `tst_lyrics` covers the YAML reader, Lyricsfile parsing (words, plain-only, instrumental, bad files), the LRC parser (fractions, several stamps per line, offset, header tags, word stamps, plain text), `.lrc` lookup, lyrics in tags, and the controller against a fake LRCLIB server (local files win and send nothing, `/get`, fallback to `/search`, caching incl. not-found, instrumental, HTTP errors, online switch off, late answers after a song change, current line follows the position). `tst_spectrum` checks the FFT and frame maker on sine waves and the background decoder on a generated WAV (speed, alignment with time, cancelling). `tst_ui` also opens the full-screen player, and opens the panel, follows a `.lrc` and seeks by clicking a line. `KAIKU_LRCLIB_URL` points Kaiku at another LRCLIB-compatible server.

**Albums:** the album tag decides (ignoring case and spaces), wherever the files are and whoever the artists are, so the same album in two folders is one album. Two different releases that share a title (two "Greatest Hits") are therefore also one album. Songs with no album tag are grouped by their folder instead (a `CD1` / `Disc 2` subfolder counts as its parent). An album whose songs name several album artists is shown as "Various Artists".
