Flashpoint PS5 0.0.8 alpha: a native PS5 app (PPSA72386) for the Flashpoint Archive.

**New in 0.0.8**
- Genres: the Arcade and Theatre sidebars filter by genre (Action, Puzzle, Tower Defense, Dress-Up, Escape and more; Comedy, Music, Parody, Stick Figure and more for animations).
- Where from: filters for games first posted on Newgrounds, Kongregate, Armor Games, Miniclip and Albino Blacksheep, using Flashpoint's own copies. A Most played filter too.
- ArcadePrehacks on the Web page: newest, popular, top rated, featured and eleven genres. Its HTML5 games open in the PS5 browser.
- The Internet Archive's Flash software library on the Web page: most played, newest, A to Z and its showcase, with search.
- Ratings: rate any game 0 to 5 stars from the details panel (Square, or tap a star).
- A Profile tab, laid out like an old video-site channel page: picture (PNG, JPEG or animated GIF), name, about, most played, top rated, recently played, your uploads and stats. Edit profile moves or hides sections and picks a layout (Classic, Banner, Cards) and a colour.
- Upload your own .swf files and your profile picture from a phone or PC on the same network (the address on the About page, then Me). Uploads show on the Web page under My uploads and play in Ruffle.

**Fixed in 0.0.8**
- Flash Museum: if a file still won't download after 0.0.7's fix ("HTTP 404 for https://flashmuseum.s3.amazonaws.com/…"), the app plays Flashpoint's copy of the same game when your library has it.
- Genre and "where from" filters get their own small search index, added once on the first start like 0.0.7's, so they stay quick on the full library.

Profiles, ratings and uploads stay on this PS5 (`/data/fpps5/profile`). Comments, friends and a chat room need a server and are planned for a later version. ArcadePrehacks and the Internet Archive haven't been tried from a PS5 yet; if one fails, a photo of the Logs page helps fix it.

**Fixed in 0.0.7**
- Arcade and Theatre stopped on "The search didn't finish" with the full library. Every page made the service read the whole library (about 400 MB) twice, and the sidebar's totals read it six times, which took longer than the app waits on a PS5. The service now adds its own search indexes to the library, once, and reads only those: a page reads about 1–20 MB the first time and almost nothing after that, since the list of matches is kept and the next pages come from it. The first start after updating spends a moment adding the indexes (the Logs page says "search indexes ready"); searches are slow until then.
- The sidebar's totals are kept until the library changes instead of being counted again every time.
- Searching while the library downloads no longer waits on the download: the download writes each batch in one go, and the two take turns with the database.
- Random order stays the same from one page to the next (choosing Random again deals a new order), and switching pages or tabs drops the searches still waiting for the old one.
- Flash Museum: Play in Ruffle stopped on "HTTP 404" for files on flashmuseum.s3.amazonaws.com. Those files only download for requests that come from Flash Museum's player page, so the service now says where it found the file (the Referer header), as a browser does. If a file still won't download, the Logs page shows how the player page names it.
- An older background service left running is replaced by the one in the app when it starts, so updates take effect without restarting the console.

**New in 0.0.6**
- Flash Museum (flashmuseum.net) on the Web page: Games, Animations, Hall of Fame and eleven genres, with search. Play in Ruffle follows the game's player page to its Flash file.
- WebP pictures, which Flash Museum uses for its logos, decoded with Google's libwebp.
- The Web page's sidebar scrolls when its lists don't fit (D-pad, mouse wheel or two fingers on the touchpad).

Flash Museum hasn't been tried from a PS5 yet: its pages were read from the web, and the player page that names each file couldn't be. If Play in Ruffle says it found no Flash file, the Logs page shows what the player page held; a photo of that helps fix it.

**Fixed in 0.0.5**
- Search crashed the app ("Game or App Error", SIGSEGV in eboot.bin). The system keyboard's library isn't loaded when a homebrew app starts, so the app's link to it pointed at nothing. The app now loads that library itself (sysmodule 0x0096) and looks its functions up.
- If the system keyboard still can't open, the app shows its own on-screen keyboard: D-pad and Cross to type, Square delete, Triangle space, Options done, Circle cancel. The touchpad pointer and a USB keyboard work in it too.

**New in 0.0.5**
- Themes, in Config: Flashpoint (the launcher's dark look), Y8 (gray page, white boxes and red underlined titles, like the classic Flash portal), Daylight, Midnight, Ember and Terminal.

**Fixed in 0.0.4**
- 0.0.3 stopped on "The app is incomplete" on every start: its background service had grown past a 4 MB limit in the app's file reader. The limit is now 64 MB, and the service is 1.9 MB instead of 4.9 MB.

**Fixed in 0.0.3**
- Search works on every web site. Dagobah uses its own search; PiczoGame and swfchan have none, so their lists are read and matched by title.
- Each tab keeps its own search. A search typed in Arcade no longer carries into Theatre or Web, where it showed in the box without being applied.
- Platform counts in the sidebar are for the open library only, and a chosen platform stays chosen when the library updates.
- After a page jump (L2/R2) the details panel shows the entry under the cursor instead of the previous one.
- When a library update finishes you stay where you were in the list instead of jumping back to the top.
- Pictures that fail to load (a slow site, a busy moment) are tried again, and switching tabs loads the new page's pictures first.
- Web lists keep loading past pages where every entry was hidden or nothing matched the search.
- Web pages and pictures are saved safely when several requests come in at once, and a saved copy is shown if a site stops answering.
- Pressing the touchpad while the pointer is hidden brings the pointer back instead of clicking a spot you can't see.
- Sorting is offered only in Arcade and Theatre (web lists come in each site's own order).
- Typing on a USB keyboard from any page searches the Arcade.

**Also in this build** (from 0.0.2, which wasn't released on its own)
- An interface laid out like the Flashpoint Launcher: Home, Arcade, Theatre, Web, Logs, Config and About, with search, sorting, a filter sidebar, a tile grid and a details panel.
- The Flashpoint library downloads itself from Flashpoint's servers on first start (no PC needed) and updates every few days. A library copied from a PC still works.
- Web: Flash from Dagobah, PiczoGame and swfchan, and "Play a .swf link" to open any Flash file in Ruffle. Entries a site marks as adult are hidden unless you turn them on in Config.
- Touchpad pointer (slide to move, press to click, two fingers to scroll), plus USB mouse and keyboard.
- A new icon, an intro with original music, and interface sounds.

**Mostly untested on a real PS5.** The interface has been seen running on a PS5; everything past the start screen was tested on a PC against the PC build of the background service, and the web sources against sample pages shaped like those sites. If something goes wrong, the Logs page shows the service's log (`/data/fpps5/fpps5.log`); please open an issue with it.

**You need**
- A PS5 that runs homebrew apps, with an ELF loader on port 9021 (etaHEN, or kstuff with elfldr). The app starts its background service through it.
- Ruffle Flash PS5 for Flash games and animations.

**Install:** unzip `PPSA72386.zip` and copy the `PPSA72386` folder to `/data/homebrew/` (or install it from a homebrew store).
