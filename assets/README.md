# assets

Everything the README and the docs embed, plus the GitHub social preview.

| File | Used by | Notes |
|------|---------|-------|
| `logo.jpg` | source image | 779x780, black interior with a #4971B7 frame |
| `social-preview.png` | `README.md`, `README_zh.md` hero; GitHub Settings -> Social preview | 1280x640 card: logo on black, title, tagline, accent rule. Displayed at 780px wide in the READMEs |
| `demo.gif` | README, under the badges | the demo. No separate `hero.gif` is planned |
| `wechat_donate.jpg` | README support section | shown at 150px wide |
| `wish.gif` | `README_zh.md`, "一把完成你的愿望" | 820x533, 2.0 s, 1.2 MB -- cut from `raw/wish_came_true.mp4` (the last 13 s of a 15-minute run at 6.5x) |
| `squad.gif` | `README_zh.md`, "一个指令，呼叫标准化多Agent队伍" | 820x533, 2.0 s, 155 KB -- from `raw/squad_monica.mp4` 18.4 s, 1.5x: the supervisor/worker graph building |
| `theme.gif` | `README_zh.md`, "主题式颜色切换" | 820x533, 2.0 s, 630 KB -- from `raw/theme.mp4` 6.9 s: the picker applies a theme |
| `raw/` | not shipped | recording instructions, kept for later |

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
an empty file. Each clip here is 2.0 s at 15 fps, which is the attention budget a README gets.

## Not doing (decided for v0.6.0)

The five extra action GIFs (`first-run`, `skill-monica`, `skill-bigbang`,
`theme`, `image-input`) are **not** part of this release. The README needs no
placeholder for them, so nothing is broken by leaving them out. `raw/README.md`
keeps the recording instructions in case they are wanted later.
