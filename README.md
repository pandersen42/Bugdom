# Bugdom

This is Pangea Software's **Bugdom** updated to run on modern operating systems.
This version, at https://github.com/jorio/bugdom, is approved by Pangea Software.

**Download the game for macOS, Windows and Linux here:** https://github.com/jorio/bugdom/releases

![Bugdom Screenshot](docs/screenshot.webp)

## Apple TV version

This fork, at https://github.com/pandersen42/Bugdom, adds a version of the game for Apple TV 4K. It’s an unofficial, non-commercial project based on Iliyas Jorio’s port, and it’s available only as source code: to play it, [build it](BUILD.md#how-to-build-the-game-for-apple-tv) with Xcode and install it on your own Apple TV.

- It needs a game controller with a thumbstick and A, B, X, and Y buttons. The Siri Remote doesn’t have enough buttons.
- It draws with Metal, through SDL_GPU. The same renderer can be used on a Mac with the CMake option `-DRENDERER_SDLGPU=ON`.
- Preferences, high scores, and saved games stay on the Apple TV. As in the original game, you can save when you finish a level.

| Action | Xbox | PlayStation |
| --- | --- | --- |
| Walk, roll, or steer | Left thumbstick or D-pad | Left thumbstick or D-pad |
| Turn the camera | Right thumbstick | Right thumbstick |
| Zoom the camera in or out | LB or RB | L1 or R1 |
| Jump | A | Cross |
| Roll into a ball, or unroll | B | Circle |
| Kick | X | Square |
| Buddy attack | Y | Triangle |
| Pause | Menu | Options |

If Rollie is hard to control, set **Thumbstick sensitivity** to **Gentle** in Settings: a light push then makes him walk instead of run.

[PORTING_PLAN.md](PORTING_PLAN.md) describes how the port was made and what’s left to test.

## About this port

Bugdom is a 1999 Macintosh game by Pangea Software. You play as Rollie McFly, a pill bug on a quest to save ladybugs from King Thorax’s iron grip on the Bugdom.

The game was bundled with some Mac models of the era. It is probably the most advanced game that uses QuickDraw 3D. Unfortunately, QuickDraw 3D has not been updated past Mac OS 9, so experiencing the game used to require booting a PowerPC Mac into OS 9 — until this port came out.

After I finished porting [Nanosaur](https://github.com/jorio/Nanosaur), Pangea offered to let me port Bugdom. I was excited to update this gem of a game because it was a childhood favorite of mine.

This port aims to provide the best way to experience Bugdom today. It introduces some modern comforts (such as support for arbitrary resolutions) and fixes some gameplay bugs. The overall experience is intended to be faithful to the spirit of the original game, so modifications to the game’s design are out of the scope of this project.

The first release of this port used a custom fork of [Quesa](https://github.com/jwwalker/Quesa) for rendering. Bugdom has switched to a tailor-made renderer as of version 1.3.1.

A port of the sequel is also available: [Bugdom 2](https://github.com/jorio/Bugdom2).

## Documentation

- [BUILD.md](BUILD.md) — How to build on macOS, Windows or Linux.
- [CHANGELOG.md](CHANGELOG.md) — Bugdom version history.
- [LICENSE.md](LICENSE.md) — Licensing information (see also below).
- [Instructions.pdf](docs/Instructions.pdf) — Original instruction manual. Int'l versions:
    [DE](docs/Instructions-DE.pdf)
    [EN](docs/Instructions-EN.pdf)
    [FR](docs/Instructions-FR.pdf)
    [IT](docs/Instructions-IT.pdf)
    [JA](docs/Instructions-JA.pdf)
    [SP](docs/Instructions-ES.pdf)
    [SV](docs/Instructions-SV.pdf)
- [SECRETS.md](SECRETS.md) — Cheat codes!

## License

Bugdom is being re-released here (https://github.com/jorio/bugdom) under the [CC BY-NC-SA 4.0](LICENSE.md) license with permission from Pangea Software, Inc.

Bugdom® is a registered trademark of Pangea Software, Inc.

## Credits

- © 1999 Pangea Software, Inc.
- Designed & developed by Brian Greenstone & Toucan Studio, Inc.
- All artwork herein is © Toucan Studio, Inc.
- All music herein is © Mike Beckett.
- This software includes portions © 2020 Iliyas Jorio.

## More Pangea stuff!

Check out my ports of other Pangea classics:
- [Billy Frontier](https://github.com/jorio/BillyFrontier)
- [Bugdom 1](https://github.com/jorio/Bugdom)
- [Bugdom 2](https://github.com/jorio/Bugdom2)
- [Cro-Mag Rally](https://github.com/jorio/CroMagRally)
- [Mighty Mike (Power Pete)](https://github.com/jorio/MightyMike)
- [Nanosaur 1](https://github.com/jorio/Nanosaur)
- [Nanosaur 2](https://github.com/jorio/Nanosaur2)
- [Otto Matic](https://github.com/jorio/OttoMatic)

All ports are provided free of charge! If you’d like to support the development of Pangea game ports, feel free to visit https://jorio.itch.io and name your own price for any of the games there. Much appreciated! 😊
