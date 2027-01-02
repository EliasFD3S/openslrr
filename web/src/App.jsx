import { useRef, useState } from "react"
import Gauge from "./components/Gauge.jsx"
import drive from "./drive.json"
import { useCountUp, useInView } from "./hooks.js"
import { Footer, Header, REPO, useInitialFragment } from "./SiteLayout.jsx"

const DOWNLOAD = `${REPO}#quick-start`
const BUILD_GUIDE = `${REPO}#build`
const DOCS = "./docs/"
const NB = " " // keeps a number and its unit together

const FEATURES = [
  {
    tag: "Garage",
    title: "Build from the chassis up",
    text: "Check the spec sheet, browse the parts catalog and fit assemblies. Hide the body to reach the engine or drag a worn part to Repair.",
  },
  {
    tag: "Driving",
    title: "Take it to the track",
    text: "Set your gearbox, ABS and traction settings. Switch between chase and cockpit cameras and drive with a keyboard or SDL3 wheel, pedals and shifter.",
  },
  {
    tag: "Physics",
    title: "Feel the consequences",
    text: "Tyres and suspension react to the road at 1,000 steps per second. An impact can buckle a panel, tear off a wheel or send loose parts across the track.",
  },
  {
    tag: "Valo City",
    title: "Line up at the lights",
    text: "Follow traffic through downtown, watch the street race demo or drive after dark. Opponent behaviour, traffic and career progression are still in development.",
  },
  {
    tag: "Graphics",
    title: "From sunlight to streetlights",
    text: "Watch reflections move across the bodywork. The engine uses Vulkan on Windows and Linux and Metal on macOS, with worker threads recording offscreen views.",
  },
  {
    tag: "Scripts",
    title: "Run the original game logic",
    text: "OpenSLRR runs the original scripts for menus, shops and races. It reads the game’s cars, maps and parts from your installation. Mod compatibility varies.",
  },
]

const SHOTS = [
  { src: "./shots/start.webp", title: "Valo City", alt: "Two cars lined up side by side at an intersection" },
  { src: "./shots/dealer.webp", title: "Used car lot", alt: "A yellow coupe with a rear wing in the dealer’s yard" },
  { src: "./shots/garage.webp", title: "Paint shop", alt: "A stripped car in the garage above the paint inventory" },
  { src: "./shots/brakes.webp", title: "Parts catalog", alt: "Brake assemblies and prices in the running gear catalog" },
  { src: "./shots/night-drive.webp", title: "Night drive", alt: "Following traffic under the lights of Valo City" },
  { src: "./shots/impact.webp", title: "Collision test", alt: "Sparks and broken glass as two cars collide on the test grid" },
]

const STATS = [
  { value: 370, suffix: "", label: "Native functions with code", decimals: 0 },
  { value: 1000, suffix: `${NB}Hz`, label: "Vehicle physics", decimals: 0 },
  { value: drive.after.whole.fps, suffix: `${NB}FPS`, label: "1080p replay · RTX 4060 Laptop", decimals: 2, href: "./graphics/#performance" },
  { value: 64, suffix: "-bit", label: "x64 and ARM64", decimals: 0 },
]

// Adds `is-visible` once the element scrolls into view; CSS does the motion.
function Reveal({ as: Tag = "div", className = "", index = 0, children, ...rest }) {
  const [ref, seen] = useInView({ threshold: 0.15 })
  return (
    <Tag
      ref={ref}
      className={`reveal ${seen ? "is-visible" : ""} ${className}`}
      style={{ "--i": index }}
      {...rest}
    >
      {children}
    </Tag>
  )
}

function Hero({ player }) {
  return (
    <section className="hero" id="top" aria-labelledby="hero-title">
      <div className="hero-bg" aria-hidden="true" />
      <div className="hero-glow" aria-hidden="true" />
      <div className="hero-content">
        <h1 id="hero-title" className="hero-title">
          <img className="hero-logo" src="./img/logo.png" alt="OpenSLRR DX11" width="960" height="455" fetchpriority="high" />
        </h1>
        <p className="hero-line">
          Build a car, race through Valo City and find out what breaks. OpenSLRR is an open-source engine in development for <strong translate="no">Street Legal Racing: Redline</strong>.
        </p>
        <div className="actions">
          <a className="pill pill-primary" href="#trailer" onClick={() => player.current?.play().catch(() => player.current?.focus())}>▶ Watch trailer · 0:41</a>
          <a className="pill" href="#download">Get the engine</a>
          <a className="pill" href="./launcher/">Launcher</a>
          <a className="pill pill-ghost" href={DOCS}>Read the docs</a>
        </div>
        <p className="hero-note">Free &amp; open source (GPL-3.0-only). You need your own copy of SLRR{NB}2.2.1 MWM.</p>
      </div>
      <a className="scroll-cue" href="#trailer" aria-label="Scroll to the trailer">
        <span aria-hidden="true" />
      </a>
    </section>
  )
}

function Trailer({ player }) {
  return (
    <section id="trailer" className="section wrap trailer" aria-labelledby="trailer-title">
      <h2 className="section-title is-visible" id="trailer-title">One More Run</h2>
      <video ref={player} controls playsInline preload="none" poster="./shots/breakaway.webp" width="1920" height="1080"
        aria-label="OpenSLRR gameplay trailer" aria-describedby="trailer-caption">
        <source src="./media/one-more-run.mp4" type="video/mp4" />
        <track kind="captions" src="./media/one-more-run.vtt" srcLang="en" label="English" />
      </video>
      <p className="caption" id="trailer-caption">
        Gameplay, race demos and collision tests captured in OpenSLRR. Edited for pace with added sound and narration.
        {" "}<a href="./media/one-more-run.mp4">Open video (MP4, 28 MB)</a>
      </p>
    </section>
  )
}

function Stat({ value, suffix, label, decimals, index, href }) {
  const [ref, seen] = useInView({ threshold: 0.5 })
  const shown = useCountUp(value, seen, 1300)
  return (
    <div ref={ref} className={`stat reveal ${seen ? "is-visible" : ""}`} style={{ "--i": index }}>
      <span className="stat-value">
        {shown.toFixed(decimals)}
        <small>{suffix}</small>
      </span>
      <span className="stat-label">{href ? <a href={href}>{label}</a> : label}</span>
    </div>
  )
}

function Stats() {
  return (
    <section className="stats" id="overview" aria-label="Key figures">
      <div className="wrap stats-grid">
        {STATS.map((s, i) => (
          <Stat key={s.label} {...s} index={i} />
        ))}
      </div>
    </section>
  )
}

function Status() {
  return (
    <section className="band status" aria-labelledby="status-title">
      <div className="wrap status-grid">
        <Gauge value={370} max={376} label="Natives with code" />
        <Reveal className="status-panel">
          <h2 id="status-title" className="section-title">Under the hood</h2>
          <p>
            The native function audit found code for 370 of 376 calls, including partial implementations.
            Three calls do nothing and three are missing. Handling, damage and full career saves still need testing.
          </p>
          <p>
            Recent work covers <a href={`${REPO}/pull/794`}>part strength</a>, <a href={`${REPO}/pull/792`}>loose parts</a>,
            {" "}<a href={`${REPO}/pull/799`}>race AI</a> and <a href={`${REPO}/pull/800`}>rendering and cameras</a>.
          </p>
          <dl className="readout">
            <div><dt>Renderer</dt><dd>Vulkan &amp; Metal · bgfx</dd></div>
            <div><dt>Physics</dt><dd>1000{NB}Hz · own thread</dd></div>
            <div><dt>Platform</dt><dd>Windows, Linux, macOS</dd></div>
            <div><dt>Licence</dt><dd>GPL-3.0-only</dd></div>
          </dl>
        </Reveal>
      </div>
    </section>
  )
}

function FeatureCard({ feature, index }) {
  const ref = useRef(null)
  // The glow follows the pointer through CSS variables, without re-rendering.
  const onPointerMove = (e) => {
    const card = ref.current
    if (!card) return
    const box = card.getBoundingClientRect()
    card.style.setProperty("--x", `${e.clientX - box.left}px`)
    card.style.setProperty("--y", `${e.clientY - box.top}px`)
  }
  return (
    <Reveal as="article" className="card" index={index}>
      <div className="card-inner" ref={ref} onPointerMove={onPointerMove}>
        <span className="card-tag" translate="no">{feature.tag}</span>
        <h3>{feature.title}</h3>
        <p>{feature.text}</p>
      </div>
    </Reveal>
  )
}

function Features() {
  return (
    <section className="section" id="features" aria-labelledby="features-title">
      <div className="wrap">
        <Reveal as="h2" id="features-title" className="section-title">Features</Reveal>
        <div className="cards">
          {FEATURES.map((f, i) => (
            <FeatureCard feature={f} index={i} key={f.title} />
          ))}
        </div>
      </div>
    </section>
  )
}

function Screens() {
  const [active, setActive] = useState(0)
  const go = (step) => setActive((i) => (i + step + SHOTS.length) % SHOTS.length)
  const onKeyDown = (e) => {
    if (e.key === "ArrowRight") { e.preventDefault(); go(1) }
    if (e.key === "ArrowLeft") { e.preventDefault(); go(-1) }
  }
  const touch = useRef(null)
  return (
    <section className="section screens" id="screens" aria-labelledby="screens-title">
      <div className="wrap">
        <div className="screens-heading">
          <Reveal as="h2" id="screens-title" className="section-title">Screenshots</Reveal>
          <a className="pill pill-primary" href="./graphics/">Compare graphics</a>
        </div>
        <Reveal
          className="stage"
          role="region"
          aria-roledescription="carousel"
          aria-label="Screenshots, use the arrow keys to change"
          tabIndex={0}
          onKeyDown={onKeyDown}
          onTouchStart={(e) => (touch.current = e.touches[0].clientX)}
          onTouchEnd={(e) => {
            if (touch.current === null) return
            const dx = e.changedTouches[0].clientX - touch.current
            if (Math.abs(dx) > 40) go(dx < 0 ? 1 : -1)
            touch.current = null
          }}
        >
          {SHOTS.map((s, i) => (
            <img
              key={s.src}
              src={s.src}
              alt={i === active ? s.alt : ""}
              aria-hidden={i !== active}
              className={i === active ? "slide is-active" : "slide"}
              width="1920"
              height="1080"
              loading={i === 0 ? "eager" : "lazy"}
            />
          ))}
          <div className="stage-bar">
            <span className="stage-title" aria-live="polite">
              {SHOTS[active].title}
              <small>{active + 1} / {SHOTS.length}</small>
            </span>
            <div className="stage-controls">
              <button className="round" onClick={() => go(-1)} aria-label="Previous screenshot">‹</button>
              <button className="round" onClick={() => go(1)} aria-label="Next screenshot">›</button>
              <a className="round round-wide" href={SHOTS[active].src} target="_blank" rel="noreferrer">Full size</a>
            </div>
          </div>
        </Reveal>
        <div className="thumbs" role="group" aria-label="Choose a screenshot">
          {SHOTS.map((s, i) => (
            <button
              key={s.src}
              className={i === active ? "thumb is-active" : "thumb"}
              onClick={() => setActive(i)}
              aria-label={`Show ${s.title}`}
              aria-current={i === active}
            >
              <img src={s.src} alt="" width="320" height="180" loading="lazy" />
            </button>
          ))}
        </div>
        <p className="caption">1920×1080 stills from the trailer, captured with SLRR{NB}2.2.1 MWM data.</p>
      </div>
    </section>
  )
}

function Download() {
  return (
    <section className="section download" id="download" aria-labelledby="download-title">
      <div className="wrap">
        <Reveal as="h2" id="download-title" className="section-title">Download</Reveal>
        <div className="download-grid">
          <Reveal className="plate plate-primary" index={0}>
            <h3>Try a development build</h3>
            <ol>
              <li>Back up your saves and keep your original SLRR{NB}2.2.1 MWM installation intact.</li>
              <li>Sign in to GitHub and download your platform’s artifact from a successful <a href={`${REPO}/actions/workflows/ci.yml?query=branch%3Amain`}>main CI run</a>. Extract the package.</li>
              <li>Use Python 3.9+ and the patch matching the package’s REVISION file to prepare a new writable game folder. Follow the quick start to launch it.</li>
            </ol>
            <a className="pill pill-primary" href={DOWNLOAD}>Open the quick start</a>
          </Reveal>
          <Reveal className="plate" index={1}>
            <h3>Build from source</h3>
            <ol>
              <li>Install CMake, Git and a 64-bit C++20 toolchain.</li>
              <li>Install the build dependencies for your platform.</li>
              <li>Clone the repository and follow the build guide.</li>
            </ol>
            <a className="pill" href={BUILD_GUIDE}>Open the build guide</a>
          </Reveal>
          <Reveal className="plate plate-wide" index={2}>
            <h3>Requirements</h3>
            <dl className="readout readout-row">
              <div><dt>OS</dt><dd>Windows, Linux, macOS</dd></div>
              <div><dt>GPU</dt><dd>Vulkan 1.1 or Metal</dd></div>
              <div><dt>Game</dt><dd>SLRR{NB}2.2.1 MWM</dd></div>
            </dl>
          </Reveal>
        </div>
      </div>
    </section>
  )
}

export default function App() {
  const player = useRef(null)
  useInitialFragment()
  return (
    <>
      <a className="skip-link" href="#main">Skip to content</a>
      <Header />
      <main id="main">
        <Hero player={player} />
        <Trailer player={player} />
        <Screens />
        <Features />
        <Stats />
        <Status />
        <Download />
      </main>
      <Footer />
    </>
  )
}
