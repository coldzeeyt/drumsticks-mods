# Drumstick's Live Overlay

A stream overlay for OBS that updates live while you play: the level, your current percent, best, attempts, session time and where you've died this session. It flashes **NEW BEST** when you beat your best.

Playing from a **start position**? The card switches to startpos mode: a STARTPOS tag, the bar fills only your run's section, **Best run** shows your furthest run from that startpos (like 34–71%), and your last few runs show up as chips so you can watch your consistency.

## Set it up in OBS

1. In your scene, click **+** under Sources and pick **Browser**.
2. Set the **URL** to `http://localhost:7272`
3. Set **Width** to `520` and **Height** to `360`. Any size works: the card scales itself to fit, so you can resize the source freely.
4. Click OK and open any level. The card shows up while you're playing and fades out in menus.

## Make it yours

Add these to the end of the URL:

- `?scale=1.5` locks the card to a fixed size instead of fitting the source (or `0.8` smaller)
- `?compact=1` gives a smaller card with just the percent, best and progress bar
- `?always=1` keeps it on screen in menus too
- Combine them with `&`, like `http://localhost:7272?scale=1.3&compact=1`

In this mod's settings:

- **Overlay opacity** fades the whole card
- **Background opacity** changes only the dark panel behind the text, all the way to fully see-through

Both update live, no need to refresh OBS.

## If it doesn't show up

- Open `http://localhost:7272` in your normal browser while you're in a level. If the card shows there, the mod works and it's an OBS setting.
- If the page doesn't load at all, another program may be using port 7272. Change the **Port** setting, restart GD, and use the new number in the URL.
