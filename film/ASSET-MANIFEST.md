# LAST SIGNAL: asset manifest (final film)

Every picture, voice and sound asset in `film/out/last-signal-final.mp4`. sha256 is truncated to 16 hex digits.
Large files are gitignored (`film/out/`, `film/captures/`) and ship with the release bundle. No third-party music, stock footage, logos or fonts other than DejaVu (Bitstream Vera licence) are used.

## Picture (per shot)

| Shot | Film s | Kind | File | sha256 | Origin | Licence |
|---|---|---|---|---|---|---|
| SH01 | 0.0–2.0 | ORIGINAL GRAPHIC | `film/out/final/build/plates/plate_carriage.mp4` | b75b215f8d54976b | film/tools/plates.py (PIL + ffmpeg), drawn for this film | original (this project, repo licence) |
| SH02 | 2.0–6.5 | ORIGINAL GRAPHIC | `film/out/final/build/plates/plate_carriage.mp4` | b75b215f8d54976b | film/tools/plates.py (PIL + ffmpeg), drawn for this film | original (this project, repo licence) |
| SH03 | 6.5–9.0 | ORIGINAL GRAPHIC | `film/out/final/build/plates/plate_cab.mp4` | a1a27dce32cb4024 | film/tools/plates.py (PIL + ffmpeg), drawn for this film | original (this project, repo licence) |
| SH04 | 9.0–11.0 | ORIGINAL GRAPHIC | `film/out/final/build/plates/plate_cab.mp4` | a1a27dce32cb4024 | film/tools/plates.py (PIL + ffmpeg), drawn for this film | original (this project, repo licence) |
| SH05 | 11.0–15.0 | ORIGINAL GRAPHIC | `film/out/final/build/plates/diagram_spad.png` | 42eb79b15d43816a | film/tools/plates.py (PIL + ffmpeg), drawn for this film | original (this project, repo licence) |
| SH06a | 15.0–20.2 | ORIGINAL GRAPHIC | `film/out/final/build/cards/card_impact_1.png` | dfeacbe9f20dc674 | film/tools/plates.py; text quoted from docs/IMPACT.md §7 / evidence run ids | original (this project, repo licence) |
| SH06b | 20.2–27.2 | ORIGINAL GRAPHIC | `film/out/final/build/cards/card_impact_2.png` | 482d9ca68850088c | film/tools/plates.py; text quoted from docs/IMPACT.md §7 / evidence run ids | original (this project, repo licence) |
| SH07 | 27.2–34.3 | ORIGINAL GRAPHIC | `film/out/final/build/plates/diagram_spad_box.png` | c5c22679b9d2155f | film/tools/plates.py (PIL + ffmpeg), drawn for this film | original (this project, repo licence) |
| SH08 | 34.3–40.5 | LIVE CAPTURE | `film/out/final/build/CAP-03_browser.mkv` | 83af33bd900a03ba | CDP screencast of host/web, live QNX run film-20261215T0830ZC1 (condition C) | our capture |
| SH09 | 40.5–46.0 | LIVE CAPTURE | `film/out/final/build/CAP-03_browser.mkv` | 83af33bd900a03ba | CDP screencast of host/web, live QNX run film-20261215T0830ZC1 (condition C) | our capture |
| SH10 | 46.0–57.4 | REPLAY | `film/out/final/build/CAP-03R_browser.mkv` | 3c653b4326a50516 | host/web REPLAY at 1x (commit 60bd465) of evidence/runs/film-20261215T0830ZC1/C/raw.ndjson + static track record (film/captures/CAP-01R/replay-film-20261215T0830ZC1.ndjson), CDP screencast | our capture |
| SH11 | 57.4–112.0 | REPLAY + LIVE TERMINAL | `film/out/final/build/take_CAP-01.mkv` | 3aeee77d377869ba | left: host/web REPLAY 1x of film-20261215T0834ZB3 raw.ndjson (film/captures/CAP-01R/take1); right: target pane script(1) recorded live in that run (film/captures/CAP-01/take3) | our capture |
| SH12 | 112.0–125.0 | REPLAY + LIVE TERMINAL | `film/out/final/build/take_CAP-01.mkv` | 3aeee77d377869ba | left: host/web REPLAY 1x of film-20261215T0834ZB3 raw.ndjson (film/captures/CAP-01R/take1); right: target pane script(1) recorded live in that run (film/captures/CAP-01/take3) | our capture |
| SH14 | 125.0–130.5 | LIVE TERMINAL | `film/out/final/build/CAP-05_term.mp4` | 2204ded20f9adcb2 | script(1) of an ssh session on the QNX target, re-typeset by term_render.py | our capture |
| SH15 | 130.5–134.4 | LIVE TERMINAL (host) | `film/out/final/build/CAP-06_term.mp4` | f386c9a41cd75a60 | script(1) of host commands over evidence/runs/final-20261215T0741Z, re-typeset | our capture |
| SH16A | 134.4–141.7 | REPLAY | `film/out/final/build/CAP-02R_browser.mkv` | 336367f097e5dcad | host/web REPLAY at 1x (commit 60bd465), bench view, of evidence/runs/film-20261215T0838ZA1/A/raw.ndjson + static track record, CDP screencast | our capture |
| SH18 | 141.7–153.3 | REPLAY | `film/out/final/build/CAP-03R_browser.mkv` | 3c653b4326a50516 | host/web REPLAY at 1x (commit 60bd465) of evidence/runs/film-20261215T0830ZC1/C/raw.ndjson + static track record (film/captures/CAP-01R/replay-film-20261215T0830ZC1.ndjson), CDP screencast | our capture |
| SH19b | 153.3–162.4 | ORIGINAL GRAPHIC | `film/out/final/build/plates/red_point_end.png` | 44240f080a05189e | film/tools/plates.py (PIL + ffmpeg), drawn for this film | original (this project, repo licence) |
| SH20 | 162.4–165.6 | ORIGINAL GRAPHIC | `film/out/final/build/cards/end_card.png` | 114d17f8fb6da903 | film/tools/plates.py; text quoted from docs/IMPACT.md §7 / evidence run ids | original (this project, repo licence) |

## Narration

| Line | File | sha256 | Length | Origin | Licence |
|---|---|---|---|---|---|
| B1 | `film/narration/out/v2_stephen_us_generative/B1.wav` | 6c8dd52a7a1befe3 | 2.83 s | Amazon Polly Stephen (generative, us-east-1); SSML `film/narration/v2_stephen_us_generative/B1.ssml` | Polly output, used under the AWS Service Terms |
| B2 | `film/narration/out/v2_stephen_us_generative/B2.wav` | da53dc82fc9ebb51 | 2.47 s | Amazon Polly Stephen (generative, us-east-1); SSML `film/narration/v2_stephen_us_generative/B2.ssml` | Polly output, used under the AWS Service Terms |
| E1 | `film/narration/out/v2_stephen_us_generative/E1.wav` | 3f0629628add3ca9 | 4.97 s | Amazon Polly Stephen (generative, us-east-1); SSML `film/narration/v2_stephen_us_generative/E1.ssml` | Polly output, used under the AWS Service Terms |
| E2 | `film/narration/out/v2_stephen_us_generative/E2.wav` | 0bf700e292d4184a | 2.26 s | Amazon Polly Stephen (generative, us-east-1); SSML `film/narration/v2_stephen_us_generative/E2.ssml` | Polly output, used under the AWS Service Terms |
| L1 | `film/narration/out/v2_stephen_us_generative/L1.wav` | bf4e571deb381012 | 10.37 s | Amazon Polly Stephen (generative, us-east-1); SSML `film/narration/v2_stephen_us_generative/L1.ssml` | Polly output, used under the AWS Service Terms |
| P1 | `film/narration/out/v2_stephen_us_generative/P1.wav` | 0c2547c250e8518e | 4.32 s | Amazon Polly Stephen (generative, us-east-1); SSML `film/narration/v2_stephen_us_generative/P1.ssml` | Polly output, used under the AWS Service Terms |
| P3 | `film/narration/out/v2_stephen_us_generative/P3.wav` | 7d77f59c9b3c93c7 | 9.74 s | Amazon Polly Stephen (generative, us-east-1); SSML `film/narration/v2_stephen_us_generative/P3.ssml` | Polly output, used under the AWS Service Terms |
| P4 | `film/narration/out/v2_stephen_us_generative/P4.wav` | 6d616a771ef4af71 | 8.26 s | Amazon Polly Stephen (generative, us-east-1); SSML `film/narration/v2_stephen_us_generative/P4.ssml` | Polly output, used under the AWS Service Terms |
| P5 | `film/narration/out/v2_stephen_us_generative/P5.wav` | 288870fb9b0ee85f | 11.28 s | Amazon Polly Stephen (generative, us-east-1); SSML `film/narration/v2_stephen_us_generative/P5.ssml` | Polly output, used under the AWS Service Terms |
| S1a | `film/narration/out/v2_stephen_us_generative/S1a.wav` | ee6f95b59b46b976 | 2.83 s | Amazon Polly Stephen (generative, us-east-1); SSML `film/narration/v2_stephen_us_generative/S1a.ssml` | Polly output, used under the AWS Service Terms |
| S1b | `film/narration/out/v2_stephen_us_generative/S1b.wav` | 80c8db8476110f3b | 4.34 s | Amazon Polly Stephen (generative, us-east-1); SSML `film/narration/v2_stephen_us_generative/S1b.ssml` | Polly output, used under the AWS Service Terms |
| S1c | `film/narration/out/v2_stephen_us_generative/S1c.wav` | 8f0c12b55327dfbb | 6.53 s | Amazon Polly Stephen (generative, us-east-1); SSML `film/narration/v2_stephen_us_generative/S1c.ssml` | Polly output, used under the AWS Service Terms |
| S1d | `film/narration/out/v2_stephen_us_generative/S1d.wav` | a4a57067bf7c79e8 | 5.93 s | Amazon Polly Stephen (generative, us-east-1); SSML `film/narration/v2_stephen_us_generative/S1d.ssml` | Polly output, used under the AWS Service Terms |
| S2a | `film/narration/out/v2_stephen_us_generative/S2a.wav` | e1eba1543e250ff1 | 4.61 s | Amazon Polly Stephen (generative, us-east-1); SSML `film/narration/v2_stephen_us_generative/S2a.ssml` | Polly output, used under the AWS Service Terms |
| S2b | `film/narration/out/v2_stephen_us_generative/S2b.wav` | d9c6653b803ccd7a | 5.33 s | Amazon Polly Stephen (generative, us-east-1); SSML `film/narration/v2_stephen_us_generative/S2b.ssml` | Polly output, used under the AWS Service Terms |
| S2c | `film/narration/out/v2_stephen_us_generative/S2c.wav` | 0bb24e0f66acdfa4 | 4.39 s | Amazon Polly Stephen (generative, us-east-1); SSML `film/narration/v2_stephen_us_generative/S2c.ssml` | Polly output, used under the AWS Service Terms |
| S2d | `film/narration/out/v2_stephen_us_generative/S2d.wav` | 0b6e03bed560b6dd | 2.45 s | Amazon Polly Stephen (generative, us-east-1); SSML `film/narration/v2_stephen_us_generative/S2d.ssml` | Polly output, used under the AWS Service Terms |
| S2e | `film/narration/out/v2_stephen_us_generative/S2e.wav` | fdf0234795562ab1 | 6.70 s | Amazon Polly Stephen (generative, us-east-1); SSML `film/narration/v2_stephen_us_generative/S2e.ssml` | Polly output, used under the AWS Service Terms |
| S3a | `film/narration/out/v2_stephen_us_generative/S3a.wav` | 1dcf00533e5e48bc | 4.56 s | Amazon Polly Stephen (generative, us-east-1); SSML `film/narration/v2_stephen_us_generative/S3a.ssml` | Polly output, used under the AWS Service Terms |
| S3c | `film/narration/out/v2_stephen_us_generative/S3c.wav` | 87a15203831b3fa9 | 1.63 s | Amazon Polly Stephen (generative, us-east-1); SSML `film/narration/v2_stephen_us_generative/S3c.ssml` | Polly output, used under the AWS Service Terms |
| S3d | `film/narration/out/v2_stephen_us_generative/S3d.wav` | e0b44bfdd8cae2ea | 5.88 s | Amazon Polly Stephen (generative, us-east-1); SSML `film/narration/v2_stephen_us_generative/S3d.ssml` | Polly output, used under the AWS Service Terms |
| S3e | `film/narration/out/v2_stephen_us_generative/S3e.wav` | f373e99a4e13c1a5 | 2.02 s | Amazon Polly Stephen (generative, us-east-1); SSML `film/narration/v2_stephen_us_generative/S3e.ssml` | Polly output, used under the AWS Service Terms |
| S3f | `film/narration/out/v2_stephen_us_generative/S3f.wav` | 4895563c5c6ac29f | 4.20 s | Amazon Polly Stephen (generative, us-east-1); SSML `film/narration/v2_stephen_us_generative/S3f.ssml` | Polly output, used under the AWS Service Terms |
| S3r | `film/narration/out/v2_stephen_us_generative/S3r.wav` | 921aacb545035018 | 2.83 s | Amazon Polly Stephen (generative, us-east-1); SSML `film/narration/v2_stephen_us_generative/S3r.ssml` | Polly output, used under the AWS Service Terms |
| S4b | `film/narration/out/v2_stephen_us_generative/S4b.wav` | a1736788761659ec | 8.64 s | Amazon Polly Stephen (generative, us-east-1); SSML `film/narration/v2_stephen_us_generative/S4b.ssml` | Polly output, used under the AWS Service Terms |

## Score and sound design

| File | sha256 | Origin | Licence |
|---|---|---|---|
| `film/out/final/stems/glass.wav` | 670b5fcbc9f994a7 | film/score/score.py (numpy synthesis, fixed seed, no samples) | original (this project) |
| `film/out/final/stems/mus_drone.wav` | fe4b92cccb379073 | film/score/score.py (numpy synthesis, fixed seed, no samples) | original (this project) |
| `film/out/final/stems/mus_motif.wav` | 9dbe1b6b8f792921 | film/score/score.py (numpy synthesis, fixed seed, no samples) | original (this project) |
| `film/out/final/stems/mus_pad.wav` | 0186bde74a05d8d2 | film/score/score.py (numpy synthesis, fixed seed, no samples) | original (this project) |
| `film/out/final/stems/mus_pulse.wav` | 84098778d6c9d555 | film/score/score.py (numpy synthesis, fixed seed, no samples) | original (this project) |
| `film/out/final/stems/mus_tension.wav` | c12467b76745fb48 | film/score/score.py (numpy synthesis, fixed seed, no samples) | original (this project) |
| `film/out/final/stems/preview_mix.wav` | c0d3182f12c13c63 | film/score/score.py (numpy synthesis, fixed seed, no samples) | original (this project) |
| `film/out/final/stems/sfx_amb.wav` | a531188c33da41e2 | film/score/score.py (numpy synthesis, fixed seed, no samples) | original (this project) |
| `film/out/final/stems/sfx_brake.wav` | 8c074c779070cb98 | film/score/score.py (numpy synthesis, fixed seed, no samples) | original (this project) |
| `film/out/final/stems/sfx_joints.wav` | 8e577b82754d7410 | film/score/score.py (numpy synthesis, fixed seed, no samples) | original (this project) |
| `film/out/final/stems/sfx_tick.wav` | 50268a9ec1d48d0b | film/score/score.py (numpy synthesis, fixed seed, no samples) | original (this project) |

## Captions

`film/out/final/build/final/lastsignal.en.srt` (eebd83a437322f37), generated from film/narration/lines.json by compose.py.

## Fonts

DejaVu Sans / Sans Mono (system package; Bitstream Vera + public-domain changes licence), used by plates, captions and the terminal re-typesetting. The product UI's own fonts appear inside captured frames only.
