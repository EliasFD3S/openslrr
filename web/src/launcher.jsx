import React from "react"
import { createRoot } from "react-dom/client"
import { Footer, Header, useInitialFragment } from "./SiteLayout.jsx"
import "./styles.css"
import "./launcher.css"

const NB = "\u00a0"
const BUILD_GUIDE = "../docs/#/build"
const SLRR_REV = "https://github.com/nedobylskiy/SLRR_rev"

const GAMES = [
  {
    id: "dx11",
    mark: "DX",
    name: "OpenSLRR DX11",
    engine: "Native engine",
    views: ["Play", "Mods", "Versions", "Settings"],
    text: (
      <>
        The open-source engine on Direct3D{NB}11. You point it at your own SLRR{NB}2.2.1 MWM folder once; the launcher
        keeps a managed copy and gives every engine build its own writable game folder and saves.
      </>
    ),
  },
  {
    id: "rev",
    mark: "RV",
    name: "SLRR_rev",
    engine: "WebGL 2 engine",
    views: ["Play", "Versions", "Settings"],
    text: (
      <>
        The standalone Windows client of{" "}
        <a href={SLRR_REV} target="_blank" rel="noreferrer" translate="no">nedobylskiy/SLRR_rev</a>. Versions are its
        GitHub release tags; the client asks for your game folder itself the first time it runs.
      </>
    ),
  },
]

const SHOTS = [
  {
    file: "play-dx11",
    title: "Play: OpenSLRR DX11",
    alt: "Launcher Play screen for OpenSLRR DX11: the game library sidebar, a grayscale track banner titled OpenSLRR DX11, the status Ready to launch with a coral Play button, and shortcuts to game files, engine build and diagnostics.",
    caption: "The selected build, its status and one Play action, with shortcuts to game files, Versions and diagnostics.",
  },
  {
    file: "play-rev",
    title: "Play: SLRR_rev",
    alt: "Launcher Play screen for SLRR_rev: the banner titled SLRR_rev with a lavender suffix, the status Build required and a View builds button.",
    caption: "SLRR_rev has its own Play screen. With no build selected yet, it points you to Versions.",
  },
  {
    file: "versions",
    title: "Versions",
    alt: "Launcher Versions screen for OpenSLRR DX11: installed builds 1.0.0, marked Selected, and 0.9.0 with a Select button; available build 1.1.0 with an Install button; a collapsed section for experimental builds and local imports.",
    caption: "Installed and available builds. Install adds a build; Select is a separate step.",
  },
  {
    file: "settings",
    title: "Settings",
    alt: "Launcher Settings screen for OpenSLRR DX11: game data with the managed MWM copy, storage locations for launcher data, the selected engine and the game copy with saves, and a diagnostics group with a support summary.",
    caption: "Game data, storage folders and an opt-in local support summary.",
  },
]

const FEATURES = [
  {
    title: "Bring your own data",
    text: "You supply your Street Legal Racing: Redline 2.2.1 MWM folder. The launcher copies what it needs and never modifies your original installation. No original game data is bundled.",
  },
  {
    title: "Side-by-side builds",
    text: "Keep several builds installed and switch between them without touching your game install. For DX11, saves are separate per engine version and are not migrated.",
  },
  {
    title: "Select is deliberate",
    text: "Installing or importing never changes what you play. Select is the step that does, and selecting an older installed build is how you roll back. A failed or cancelled install keeps your selection.",
  },
  {
    title: "Several install sources",
    text: "Official stable releases, a trusted local engine ZIP, a built engine folder, or opt-in experimental branch builds.",
  },
  {
    title: "Clear provenance",
    text: "Each installed DX11 build shows its origin: official release with tag and SHA-256, local import marked “origin not authenticated”, branch build with commit, or “origin not recorded”. An SLRR_rev build records its release tag, exact commit and the SHA-256 of the downloaded file.",
  },
  {
    title: "Mods for DX11",
    text: "Subscribe to mods from an online catalog, with every download checked against its SHA-256, or install your own ZIP or folder. Enable or disable them and set their load order; conflicts are listed and the later mod wins. Mods are applied to the selected build’s game copy at Play and taken off cleanly when disabled.",
  },
  {
    title: "Local support tools",
    text: "Shortcuts to the folders the launcher manages, and a support summary it creates only when you ask, with paths and user name hidden by default. You preview it, then copy or save it.",
  },
  {
    title: "No telemetry",
    text: "Nothing is uploaded. The support summary stays on your computer unless you share it yourself.",
  },
]

const MILESTONES = ["Preparing game files", "Starting game", "Game process running", "Ready to launch"]

function Banner() {
  return (
    <section className="c-hero" aria-labelledby="launcher-title">
      <div className="wrap">
        <div className="c-banner">
          <img className="c-mark" src="./art/mark.svg" alt="" width="60" height="51" />
          <p className="c-eyebrow">Desktop launcher · Play on Windows{NB}x64</p>
          <h1 id="launcher-title" className="c-title" translate="no">
            OpenSLRR <span>Launcher</span>
          </h1>
          <p className="c-pitch">
            Install, select and launch <b translate="no">OpenSLRR DX11</b> with your own SLRR{NB}2.2.1 MWM data, or the{" "}
            <b translate="no">SLRR_rev</b> client.
          </p>
          <div className="c-actions">
            <a className="c-btn c-btn-primary" href="#first-run">How it works</a>
            <a className="c-btn" href="#gallery">See the screens</a>
          </div>
        </div>
        <div className="c-statusbar">
          <div>
            <h2 className="c-status">No public download here</h2>
            <p>
              This website offers no launcher installer, and the launcher repository is private. To run OpenSLRR without
              the launcher, build the engine from source.
            </p>
          </div>
          <a className="c-btn" href={BUILD_GUIDE}>Engine build guide</a>
        </div>
      </div>
    </section>
  )
}

function SectionHead({ id, label, title, children }) {
  return (
    <header className="c-head">
      <p className="c-label">{label}</p>
      <h2 id={id}>{title}</h2>
      {children && <p className="c-lede">{children}</p>}
    </header>
  )
}

function Games() {
  return (
    <section className="c-section" id="games" aria-labelledby="games-title">
      <div className="wrap">
        <SectionHead id="games-title" label="Game library" title="Two games, one picker">
          A sidebar game picker switches between them. Each game has its own Play, Versions and Settings, and the
          launcher remembers the game you picked.
        </SectionHead>
        <ul className="c-games">
          {GAMES.map((g) => (
            <li key={g.id} className={`c-game c-game-${g.id}`}>
              <div className="c-game-id">
                <span className="c-game-mark" aria-hidden="true">{g.mark}</span>
                <div>
                  <h3 translate="no">{g.id === "rev" ? <>SLRR<span className="c-rev">_rev</span></> : g.name}</h3>
                  <p>{g.engine}</p>
                </div>
              </div>
              <p className="c-game-text">{g.text}</p>
              <ul className="c-chips" aria-label={`${g.name} screens`}>
                {g.views.map((v) => <li key={v}>{v}</li>)}
              </ul>
            </li>
          ))}
        </ul>
      </div>
    </section>
  )
}

function Gallery() {
  return (
    <section className="c-section" id="gallery" aria-labelledby="gallery-title">
      <div className="wrap">
        <SectionHead id="gallery-title" label="Gallery" title="The launcher screens">
          These captures show the launcher interface with sample data, not gameplay.
        </SectionHead>
        <div className="c-gallery">
          {SHOTS.map((s) => (
            <figure key={s.file} className="c-shot">
              <img
                src={`./shots/${s.file}.webp`}
                srcSet={`./shots/${s.file}-560.webp 560w, ./shots/${s.file}.webp 1120w`}
                sizes="(min-width: 1180px) 566px, (min-width: 761px) calc(50vw - 24px), calc(100vw - 32px)"
                width="1120"
                height="720"
                alt={s.alt}
                loading="lazy"
                decoding="async"
              />
              <figcaption>
                <strong>{s.title}</strong>
                <span>{s.caption}</span>
              </figcaption>
            </figure>
          ))}
        </div>
      </div>
    </section>
  )
}

function Features() {
  return (
    <section className="c-section" id="features" aria-labelledby="features-title">
      <div className="wrap">
        <SectionHead id="features-title" label="Features" title="What it does" />
        <ul className="c-features">
          {FEATURES.map((f) => (
            <li key={f.title} className="c-panel">
              <h3>{f.title}</h3>
              <p>{f.text}</p>
            </li>
          ))}
        </ul>
        <div className="c-panel c-milestones">
          <h3 id="milestones-title">Visible launch milestones</h3>
          <ol aria-labelledby="milestones-title">
            {MILESTONES.map((m, i) => (
              <li key={m}>
                <span className="c-index" aria-hidden="true">{i + 1}</span>
                {i === MILESTONES.length - 1 ? `${m} again` : m}
              </li>
            ))}
          </ol>
          <p>
            After a normal exit, Play is ready again. If the start or exit fails, the launcher reports why. A running
            process and a normal exit are not gameplay verification.
          </p>
        </div>
        <p className="c-note">Out of scope for this version: launcher self-update, and mods for SLRR_rev.</p>
      </div>
    </section>
  )
}

function FirstRun() {
  return (
    <section className="c-section" id="first-run" aria-labelledby="first-run-title">
      <div className="wrap">
        <SectionHead id="first-run-title" label="First run" title="How it works" />
        <ol className="c-steps">
          <li className="c-panel">
            <span className="c-index" aria-hidden="true">1</span>
            <div>
              <h3>Pick a game</h3>
              <p>Use the sidebar to pick <b translate="no">OpenSLRR DX11</b> or <b translate="no">SLRR_rev</b>.</p>
            </div>
          </li>
          <li className="c-panel">
            <span className="c-index" aria-hidden="true">2</span>
            <div>
              <h3>Set up its data</h3>
              <p>
                For DX11, on <b>Play</b>, choose your SLRR{NB}2.2.1 MWM folder containing <code translate="no">MW_Mod.rpk</code>.
                The launcher copies the data it needs, leaves the original untouched and checks free space first.
                SLRR_rev needs nothing here: its client asks for your game folder itself.
              </p>
            </div>
          </li>
          <li className="c-panel">
            <span className="c-index" aria-hidden="true">3</span>
            <div>
              <h3>Install, then select a build</h3>
              <p>
                Open <b>Versions</b>, press <b>Check releases</b> and <b>Install</b> the build you want. Installing never
                selects it: press <b>Select</b> on it under Installed builds. To roll back, select an older installed build.
              </p>
            </div>
          </li>
          <li className="c-panel">
            <span className="c-index c-index-accent" aria-hidden="true">4</span>
            <div>
              <h3>Play</h3>
              <p>
                Return to <b>Play</b>, check the selected build and launch it. For DX11, enabled mods are applied to that
                build’s game copy first.
              </p>
            </div>
          </li>
        </ol>
      </div>
    </section>
  )
}

function Requirements() {
  return (
    <section className="c-section" id="requirements" aria-labelledby="requirements-title">
      <div className="wrap c-split">
        <div className="c-panel c-group">
          <h2 className="c-group-head" id="requirements-title">What you need</h2>
          <ul>
            <li>
              <h3>Windows{NB}10 or 11, x64</h3>
              <p>Engine installation and Play currently require Windows x64.</p>
            </li>
            <li>
              <h3>A Direct3D{NB}11 GPU</h3>
              <p>For OpenSLRR DX11.</p>
            </li>
            <li>
              <h3>Microsoft Edge WebView2 Runtime</h3>
              <p>The launcher window uses it, and SLRR_rev needs it.</p>
            </li>
            <li>
              <h3>Your own copy of SLRR{NB}2.2.1 MWM</h3>
              <p>
                Street Legal Racing: Redline 2.2.1 MWM, with room for the managed copy plus a writable copy for each
                engine build you play. No original game data is included.
              </p>
            </li>
          </ul>
        </div>
        <div className="c-panel c-group">
          <h2 className="c-group-head" id="engine-title">Without the launcher</h2>
          <div className="c-group-body">
            <p>
              The launcher is not offered for download on this website. OpenSLRR itself is open source: build the engine
              and run it with your own game data by following the public guide.
            </p>
            <a className="c-btn c-btn-primary" href={BUILD_GUIDE}>Build the engine</a>
          </div>
        </div>
      </div>
    </section>
  )
}

function Credits() {
  return (
    <section className="c-credits" aria-label="Artwork and font credits">
      <div className="wrap">
        <p>
          The launcher mark and the fictional track diagram come from the OpenSLRR Launcher; both are used
          under the launcher's <a href="./art/track-LICENSE.txt">MIT licence</a>. Fonts: Barlow Condensed and Inter, served from this
          site under the SIL Open Font License (<a href="./fonts/BarlowCondensed-OFL.txt">Barlow Condensed licence</a>,{" "}
          <a href="./fonts/Inter-OFL.txt">Inter licence</a>, <a href="./fonts/README.txt">font sources</a>).
        </p>
      </div>
    </section>
  )
}

function Launcher() {
  useInitialFragment()
  return (
    <>
      <a className="skip-link" href="#main">Skip to content</a>
      <Header page="launcher" />
      <main id="main" tabIndex={-1}>
        <Banner />
        <Games />
        <Gallery />
        <Features />
        <FirstRun />
        <Requirements />
        <Credits />
      </main>
      <Footer page="launcher" />
    </>
  )
}

createRoot(document.getElementById("root")).render(
  <React.StrictMode>
    <Launcher />
  </React.StrictMode>,
)
