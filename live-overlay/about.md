# Drumstick's Live Overlay

A stream overlay that updates live while you play: level, current percent, best, attempts, session time and where you've died this session. It flashes NEW BEST when you beat your best.

In OBS: add a **Browser Source**, set the URL to `http://localhost:7272`, width 520, height 330. That's it.

Extras: add `?scale=1.5` to the URL to make it bigger, `?compact=1` for a smaller version, `?always=1` to keep it visible outside levels.
