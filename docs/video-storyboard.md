# CabAlign – Storyboard Erklär-Animation

Ziel: In etwa 35 Sekunden mit kurzem Voice-over zeigen, was CabAlign macht. Der echte Cabinet-Controller
wird erkannt, und der virtuelle Flippertisch legt sich exakt darauf.

| Eckdaten | |
|---|---|
| Länge | ca. 35 s |
| Format | 1920×1080, 30 fps (Frames unten bei 30 fps) |
| Look | dunkles Studio, weiches Rim-Light, Akzentfarbe Cyan wie im Logo (#00E5FF), Grün für „passt“ |
| Ton | Musik und Soundeffekte mit ElevenLabs, siehe [Ton](#ton-elevenlabs) |

## Shot-Übersicht

| # | Zeit | Frames | Inhalt | Kamera |
|---|---|---|---|---|
| 1 | 0–3 s | 1–90 | Quest-Brille | Close-up, langsamer Orbit |
| 2 | 3–7 s | 91–210 | Cabinet-Controller erscheint | Dolly zurück, Totale |
| 3 | 7–10 s | 211–300 | Quest-Halter wird am Cabinet montiert | Halbnah, seitlich |
| 4 | 10–13 s | 301–390 | Controller rastet im Halter ein | Close-up auf den Halter |
| 5 | 13–19 s | 391–570 | Scan: das Wireframe entsteht | Halbtotale, leicht von oben |
| 6 | 19–22 s | 571–660 | Wireframe steht, der Ring wird grün | Langsamer Schwenk |
| 7 | 22–29 s | 661–870 | Flippertisch erscheint und richtet sich aus | Spielerperspektive |
| 8 | 29–35 s | 871–1050 | Logo und Untertitel | Statisch, Fade |

## Shots im Detail

### 1 – Die Brille (0–3 s)
- **Bild:** Schwarz. Die Quest 3 taucht aus dem Dunkel auf, Rim-Light streicht über das Visier.
- **Bewegung:** Die Brille dreht sich langsam um etwa 30° zur Kamera.
- **Übergang:** Die Kamera fährt am Visier vorbei, Match-Cut in Shot 2.
- **Optional:** Ein kurzer cyan Lichtreflex auf den Tracking-Kameras deutet an, dass die Brille den Raum sieht.

### 2 – Der Cabinet-Controller (3–7 s)
- **Bild:** Der Cabinet-Controller steht auf einem Tisch (Lockbar, Flipper-Buttons, Plunger), mit neutralem Material.
- **Bewegung:** Dolly zurück von der Lockbar bis zur Totale; der Controller steht frei im Raum.
- **Stimmung:** Er ist das reale Objekt, das später die Referenz ist.

### 3 – Der Quest-Halter (7–10 s)
- **Bild:** Der Halter (siehe gedruckter Stand aus der README) schwebt von oben heran und setzt seitlich am Cabinet an.
- **Bewegung:** Ease-in, kurzes Nachfedern (2–3 Frames Overshoot), dazu ein dezenter Staub- oder Lichtpuls.
- **Botschaft:** Der Halter sitzt fest am Cabinet und bewegt sich nicht mehr.

### 4 – Controller in den Halter (10–13 s)
- **Bild:** Der linke Touch-Controller gleitet in den Halter, dazu ein Klick-Sound und ein kleiner Lichtblitz.
- **Detail:** Danach erscheint der **weiße Ring** um den Kopf des Controllers, wie der Stand-Ring in CabAlign.
- **Kamera:** Close-up, die Schärfe liegt auf dem Ring, das Cabinet ist unscharf im Hintergrund.

### 5 – Scan, das Wireframe entsteht (13–19 s)
- **Bild:** Vom Controller aus läuft eine cyan Scan-Ebene über das Cabinet, von der Lockbar bis zum Kopfende.
- **Effekt:** Hinter der Scan-Linie zeichnen sich die Kanten als Wireframe: Lockbar, Seitenleisten, Glasfläche.
- **Einblender:** **„F7 – Setup“** als kleines Tasten-Icon unten links, mit dem Scan-Start eingeblendet und mit dem Ende von Shot 5 ausgeblendet.
- **Ton:** Sweep-Sound, synchron mit der Scan-Ebene.

### 6 – Wireframe steht (19–22 s)
- **Bild:** Das reale Cabinet wird halbtransparent und dunkel, das cyan Wireframe leuchtet darüber.
- **Detail:** Der Ring am Controller wechselt von Weiß zu **Grün**: Die Referenz ist gespeichert.
- **Kamera:** Langsamer Schwenk in Richtung Spielerposition, als Vorbereitung für Shot 7.

### 7 – Der Flippertisch richtet sich aus (22–29 s)
- **Bild:** Ein virtueller Flippertisch (Playfield, Seitenwände, Backbox) materialisiert sich mit Partikeln oder Dissolve.
- **Fehlstellung:** Er erscheint absichtlich falsch: etwa 40 cm versetzt, 15° verdreht, etwas zu hoch.
- **Ausrichtung:** Er gleitet auf das Wireframe zu, dreht sich ein und rastet ein.
  - Kurz vor dem Ziel wird er langsamer.
  - Beim Einrasten blitzen die Wireframe-Kanten kurz grün auf, dazu der Snap-Sound.
- **Ergebnis:** Danach blendet das Wireframe aus. Der Tisch sitzt exakt auf dem Cabinet, die Lockbar deckt sich mit der echten.
- **Kamera:** Aus der Spielerperspektive (Kopfhöhe hinter der Lockbar), damit klar wird: so sieht man es in VR.

### 8 – Logo und Untertitel (29–35 s)
- **Bild:** Die Szene blendet ins Dunkle, das CabAlign-Logo (`docs/logo.png`) fadet ein.
- **Untertitel (Englisch):** Er erscheint etwa 0,5 s nach dem Logo: *„Your VR pinball table – exactly where your cabinet is.“*
- **Ende:** Darunter, klein: `github.com/<repo>` bzw. „OpenXR layer for Visual Pinball X“. Halten bis 35 s, dann Schwarz.

## Umsetzung in Blender

**Collections:** `Headset`, `Cabinet`, `Stand`, `Controller`, `Wireframe`, `Table`, `Overlay`.

**Assets:**
- Quest 3 und Touch-Controller: vereinfachte eigene Modelle (keine Original-CAD-Daten von Meta nötig).
- Cabinet-Controller: Box mit Lockbar, Buttons und Plunger.
- Halter: das STL des Stands aus der README importieren.
- Flippertisch: ein schlichtes Playfield mit Seitenwänden und Backbox reicht.

**Wireframe:**
- Kopie des Cabinet-Meshes mit *Wireframe*-Modifier (Thickness ≈ 3 mm) und Emission-Shader in Cyan.
- Alternativ Geometry Nodes *Mesh to Curve* für saubere Kanten wie im Logo.

**Scan-Effekt:**
- Ein Empty als Scan-Position. Im Wireframe-Material vergleicht ein *Separate XYZ* die Objektkoordinate mit der Position des Empty.
- Ein *Map Range* auf Alpha und Emission blendet alles hinter der Linie ein.
- Die Scan-Ebene selbst ist eine Plane mit additivem Emission-Material.

**Ring:** ein Torus mit Emission. Die Farbe wird über einen *Mix*-Node von Weiß nach Grün keyframed.

**Tisch-Ausrichtung:**
- Die Keyframes auf Location und Rotation des `Table`-Parents liegen auf F661 (Fehlstellung) und F840 (Ziel).
- Interpolation *Bezier* mit Ease-out; für das Nachfedern 2–3 Frames Overshoot im Graph Editor.

**Dissolve:** Noise-Texture → *Color Ramp* → Alpha (*Alpha Blend* bzw. in Cycles *Transparent BSDF*), die Ramp-Position keyframen.

**Logo und Text:** eine Image-Plane mit `logo.png` vor der Kamera, oder das Logo und den Untertitel im Compositor bzw. Video-Sequencer überblenden (einfacher zu timen).

**Render:**
- EEVEE mit Bloom für das Glühen der Emission-Kanten.
- Ein Motion-Blur-Test lohnt sich bei Shot 3 und Shot 7.

## Ton (ElevenLabs)

Voice-over, Musik und Soundeffekte entstehen in ElevenLabs und werden im Video-Sequencer von
Blender auf die Frames gelegt. Die Prompts sind auf Englisch, weil ElevenLabs damit am
zuverlässigsten arbeitet. Die Zeiten passen zur aktuellen video.blend (Start bei Frame 0, 30 fps).

### Voice-over

**Stimme** (für *Voice Design*):
> Calm, confident narrator in their mid-thirties, neutral American accent, warm and slightly techy, like a modern product trailer. Clean close-mic studio recording, no room echo, relaxed pace.

Einstellungen als Startpunkt: Stability 50 %, Similarity 75 %, Style 0–10 %.

**Text** (pro Zeile einzeln erzeugen, dann auf die Startzeit legen):

| # | Start | Bild | Text |
|---|---|---|---|
| V1 | 1,0 s | Kamera fährt aus der Brille | *You're in VR. But where exactly is your cabinet?* |
| V2 | 7,2 s | Halter und Controller | *Mount the stand. Drop in your left controller.* |
| V3 | 12,6 s | Scan-Kegel | *Hold F7, and CabAlign measures the controller and traces your cabinet.* |
| V3b | 17,5 s | Wireframe steht | *Then fine-tune the mesh in Quest 3 passthrough.* |
| V4 | 20,8 s | Ring wird grün (Frame 624–636) | *Reference saved.* |
| V5 | 22,5 s | Tisch erscheint | *Your virtual table sits exactly on the real one.* |
| V6 | 25,8 s | Tisch steht, Snap | *No more re-aligning every session, not even when you hand the headset to player two.* |
| V7 | 31,0 s | Logo | *CabAlign. Your VR pinball table, exactly where your cabinet is.* |

Jede Zeile ist so kurz, dass sie vor dem nächsten Bildwechsel endet. Wird eine Zeile zu lang,
in ElevenLabs die Geschwindigkeit leicht erhöhen statt Text zu kürzen.

### Musik

Ein Track, 38 s:
> Calm ambient synth pad, dark blue and futuristic, slow build. Soft airy rise in the first 6 seconds, subtle pulsing arpeggio from 13 s, gentle swell at 22 s, resolves on a warm chord at 30 s, fades out at 38 s. Leave space for a voice-over: no lead melody, no drums, no vocals.

### Soundeffekte

| # | Frame | Zeit | Länge | Prompt |
|---|---|---|---|---|
| S1 | 30 | 1,0 s | 5 s | Smooth cinematic camera whoosh pulling back, airy, slowly fading |
| S2 | 211 | 7,0 s | 2,5 s | Plastic bracket descending and settling onto a wooden cabinet, soft thud with a tiny bounce |
| S3 | 330 | 11,0 s | 0,5 s | Crisp plastic click of a VR controller snapping into a holder |
| S4 | 340 | 11,3 s | 1 s | Soft futuristic UI chime, single bright tone |
| S5 | 391 | 13,0 s | 6 s | Futuristic projected light beam scanning, steady electric hum with a soft shimmer moving slowly forward |
| S6 | 624 | 20,8 s | 1 s | Positive confirmation beep, two short rising tones, clean UI sound |
| S7 | 645 | 21,5 s | 2 s | Digital dissolve and materialize transition, sparkly shimmer |
| S8 | 840 | 28,0 s | 1 s | Satisfying soft magnetic snap, clean lock-in with short reverb tail |
| S9 | 875 | 29,2 s | 3 s | Elegant soft logo reveal, warm shimmering swell |

### Mischung

- Voice-over vorne, Soundeffekte etwa −6 dB darunter, Musik etwa −14 dB.
- Unter dem Voice-over die Musik um weitere 3–4 dB absenken.
- Die Frames sind Startpunkte: nach dem Einlegen im Sequencer an die tatsächlichen Keyframes anpassen.

## Credits

Das Quest-3-Modell steht unter CC BY 4.0: Der Autor muss genannt werden, mit Link zur Lizenz und
dem Hinweis, dass das Modell verändert wurde. Diesen Text in die Videobeschreibung (YouTube) übernehmen:

> 3D model "Oculus Quest 3" by AVILOV (https://sketchfab.com/avilov), licensed under CC BY 4.0
> (http://creativecommons.org/licenses/by/4.0/). Source:
> https://sketchfab.com/3d-models/oculus-quest-3-f4b794fc21784cd2a78392af05e0b597 – scaled, posed and animated.
> Pinball cabinet: PinCab Template Toolkit by Sixtoe (https://vpuniverse.com/files/file/6349-pincab-template-toolkit/),
> based on models by 3rdaxis and Flupper.
> Controller stand: Quest 3 controller stand by sugamo (https://www.printables.com/model/614080-quest3-controller-stand), public domain.
> Voice-over, music and sound effects: ElevenLabs.

## Ausgabe

**MP4** (README-Link und YouTube): 1920×1080, 30 fps, H.264, mit Ton. In Blender unter
*Output → FFmpeg Video*, Container MPEG-4, Audio AAC.

**GIF** (direkt in der README, ohne Ton):
- Inhalt: Shots 5–7, Frames 391–870 (13–29 s, also 16 s).
- Format: 800 px breit, 15 fps, ca. 5–8 MB. GitHub zeigt GIFs bis 10 MB direkt an.
- Ohne Ton erklärt sich der Snap über das grüne Aufblitzen. Den Einblender „F7 – Setup“ im GIF unbedingt drin lassen.
- Erzeugen aus dem fertigen MP4 mit ffmpeg (zwei Durchgänge für eine saubere Palette):

```powershell
ffmpeg -ss 13 -t 16 -i cabalign.mp4 -vf "fps=15,scale=800:-1:flags=lanczos,palettegen=stats_mode=diff" palette.png
```

```powershell
ffmpeg -ss 13 -t 16 -i cabalign.mp4 -i palette.png -lavfi "fps=15,scale=800:-1:flags=lanczos [x]; [x][1:v] paletteuse=dither=bayer:bayer_scale=4" docs/cabalign.gif
```

- Ist das GIF zu groß: auf 640 px Breite oder 12 fps gehen.
- In der README unter dem Logo einbinden: `![CabAlign in action](docs/cabalign.gif)`.
