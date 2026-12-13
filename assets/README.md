# assets

Everything the README and the docs embed, plus the GitHub social preview.

| File | Used by | Notes |
|------|---------|-------|
| `logo.jpg` | source image | 779x780, black interior with a #4971B7 frame |
| `social-preview.png` | `README.md`, `README_zh.md` hero; GitHub Settings -> Social preview | 1280x640 card: logo on black, title, tagline, accent rule. Displayed at 780px wide in the READMEs |
| `demo.gif` | README, under the badges | the demo. No separate `hero.gif` is planned |
| `wechat_donate.jpg` | README support section | shown at 150px wide |
| `hero.gif` | `README_zh.md` hero | 1200x780, 6.5 s, 6.7 MB -- `raw/hero.mp4` from 2 s at 6.5x, 10 fps, displayed at 900 so the browser does the downscale |
| `wish.gif` | `README_zh.md`, "一把完成你的愿望" | 1920x446, 4.9 s, 226 KB -- `raw/wish.mp4` from 2 s at 3.5x, cropped to the composer (native width) |
| `pet.gif` | same section, the payoff | 532x636, 4.4 s, 559 KB -- `raw/wish_came_true.mp4` 5.4 s, crop 266x318 at 1260,960 (the measured sprite box plus 20 px), shown at 2x its native size; the two grey lines of transcript overlap the cat horizontally and cannot be cropped out |
| `squad.gif` | `README_zh.md`, "一个指令，呼叫标准化多Agent队伍" | 1920x1248, 11.9 s, 1.0 MB -- `raw/squad_monica.mp4` from 6 s at 3.5x, native width |
| `theme.gif` | `README_zh.md`, "主题式颜色切换" | 1920x1248, 3.6 s, 2.2 MB -- `raw/theme.mp4` 9.8-13.4 s (the biggest measured colour jump), native width |

## Rules

- Embeds use relative paths (`assets/xxx.gif`), never absolute local paths.
- A GIF is only committed when it is under 5 MB; otherwise lower the frame rate
  or trim the clip, do not commit the video.
- Source recordings stay in `raw/` and are not referenced from any page.

## Regenerating the social preview

`python assets/make-social-preview.py` -- the script is committed, and it reads its colours from
`application/projv_files/theme/projv.json`, so the card follows the theme instead of drifting from it.

## Cutting a clip

`raw/*.mp4` are the source recordings and stay out of git. A clip is one moment, found by eye first:

    # frames every few seconds, to choose the window
    ffmpeg -ss 6.9 -i raw/theme.mp4 -frames:v 1 -vf scale=760:-1 frame.png

    # then two passes: palette, then the GIF
    ffmpeg -ss 6.9 -t 2 -i raw/theme.mp4 -vf "setpts=(PTS-STARTPTS)/1.0,fps=15,scale=820:-1,palettegen" pal.png
    ffmpeg -ss 6.9 -t 2 -i raw/theme.mp4 -i pal.png -lavfi "setpts=(PTS-STARTPTS)/1.0,fps=15,scale=820:-1[x];[x][1:v]paletteuse" -loop 0 out.gif

`setpts=(PTS-STARTPTS)/speed` is the time compression; `setpts=PTS-start/speed` is a shift and gives
an empty file. Clips are authored at the recording's own resolution (1920 px wide for the studio) and displayed
at 900 -- GitHub's text column -- so the downscale happens in the browser and the text stays
crisp. Frame rate is what the motion needs: 10 fps for a 6.5x fast-forward, 15 for a crop.

## Not doing (decided for v0.6.0)

The five extra action GIFs (`first-run`, `skill-monica`, `skill-bigbang`,
`theme`, `image-input`) are **not** part of this release. The README needs no
placeholder for them, so nothing is broken by leaving them out. `raw/README.md`
keeps the recording instructions in case they are wanted later.
