import React, { useLayoutEffect, useRef, useState } from "react"
import { createRoot } from "react-dom/client"
import { Footer, Header, REPO, useInitialFragment } from "./SiteLayout.jsx"
import DriveResults from "./components/DriveResults.jsx"
import "./styles.css"
import "./graphics.css"

const scenes = [
  {
    id: "sunlight", title: "Sunlight", time: "13:00 · 54 s",
    alt: "A red Baiern passing a white van and a station wagon in Valo City",
    detail: "Look at the grille of the white van, the road markings and the highlights on the red paint.",
  },
  {
    id: "downtown", title: "City shade", time: "13:00 · 9 s",
    alt: "The Baiern beside a yellow taxi in the shadow of a city block",
    detail: "Compare the sky reflected in the rear window and the colour of the paint in the shade.",
  },
  {
    id: "pavement", title: "Asphalt", time: "13:00 · 25 s",
    alt: "Cars crossing a wide intersection on a sunny afternoon",
    detail: "Compare the road surface in direct light and the shadows where the tyres meet the road.",
  },
  {
    id: "street", title: "Bridge", time: "13:00 · 42 s",
    alt: "The Baiern under the steel arches of a bridge",
    detail: "Follow the shadow of the steelwork across the lanes and the roof of the car.",
  },
  {
    id: "dusk", title: "Dusk", time: "Dusk · 9 s",
    alt: "An oncoming taxi in blue shadows at sunset",
    detail: "Notice the low evening light on the roof and the oncoming taxi’s headlights.",
  },
  {
    id: "lamps", title: "Night", time: "22:00 · 9 s",
    alt: "A taxi approaching the Baiern beside a lit service station",
    detail: "The taxi lights up the road in front of it. Look for the narrow reflection along the car’s left side.",
  },
  {
    id: "junction", title: "Street lamps", time: "22:00 · 15 s",
    alt: "The car approaching a wide, lamp-lit junction",
    detail: "Compare the pools of light on the asphalt and the reflection of the lamps on the boot lid.",
  },
  {
    id: "mist", title: "Fog", time: "Fog · 9 s",
    alt: "An oncoming taxi and distant buildings in thick fog",
    detail: "Look at the taxi in the middle distance and how its headlights and windscreen fade into the fog.",
  },
  {
    id: "track", title: "Headlights", time: "Test track · 22:00 · 4 s",
    alt: "Headlight beams falling on a dark, empty test track",
    detail: "Compare the spread of the two beams and the light reaching the centre line.",
  },
  {
    id: "garage", title: "Garage", time: "Garage · 6 s",
    alt: "The red Baiern viewed from the side on a workshop lift",
    detail: "Follow the fluorescent lights across the door panels, side glass and bonnet.",
  },
]

const full = (scene, side) => `./shots/${scene.id}-${side}.webp`

function SplitView({ scene, split, setSplit, expanded = false }) {
  const [loaded, setLoaded] = useState({ before: false, after: false })
  const [error, setError] = useState(false)
  const ready = loaded.before && loaded.after && !error
  return (
    <div className="stage split-view" style={{ "--cut": `${split}%` }} aria-busy={!ready && !error}>
      {["after", "before"].map((side) => (
        <picture key={side} className={`layer layer-${side}`} hidden={!ready}>
          {!expanded && <source media="(max-width: 800px)" srcSet={`./shots/${scene.id}-${side}-960.webp`} />}
          <img
            src={full(scene, side)}
            alt={`${scene.alt}, ${side} the update`}
            width="1920"
            height="1080"
            fetchpriority="high"
            onLoad={() => setLoaded((current) => ({ ...current, [side]: true }))}
            onError={() => setError(true)}
          />
        </picture>
      ))}
      {!ready && <span className="split-status" role="status">{error ? "Couldn’t load this scene. Try the 1080p links." : "Loading both frames…"}</span>}
      {ready && (
        <>
          {split > 25 && <span className="side-label side-before">Before</span>}
          {split < 75 && <span className="side-label side-after">After</span>}
          <div className="divider" aria-hidden="true">
            <span>
              <svg width="30" height="20" viewBox="0 0 30 20" fill="none" stroke="currentColor" strokeWidth="2.5">
                <path d="M10 4 4 10l6 6M20 4l6 6-6 6" />
              </svg>
            </span>
          </div>
          <input type="range" className="overlay-range" min="0" max="100" value={split}
            aria-label={`${scene.title} comparison divider`}
            aria-valuetext={`${split}% before, ${100 - split}% after`}
            onChange={(e) => setSplit(e.target.valueAsNumber)}
          />
        </>
      )}
    </div>
  )
}

function FrameLinks({ scene }) {
  return (
    <div className="frame-links">
      <span>1080p</span>
      <a href={full(scene, "before")} target="_blank" rel="noreferrer">Before</a>
      <a href={full(scene, "after")} target="_blank" rel="noreferrer">After</a>
    </div>
  )
}

function SceneControls({ choose, index, children }) {
  return (
    <div className="stage-controls">
      <button type="button" className="round" aria-label="Previous scene" onClick={() => choose(index - 1)}>‹</button>
      <button type="button" className="round" aria-label="Next scene" onClick={() => choose(index + 1)}>›</button>
      {children}
    </div>
  )
}

function Gallery() {
  const [index, setIndex] = useState(() => {
    const id = new URLSearchParams(window.location.search).get("scene")
    return Math.max(0, scenes.findIndex((scene) => scene.id === id))
  })
  const [split, setSplit] = useState(50)
  const [expanded, setExpanded] = useState(false)
  const dialog = useRef(null)
  const strip = useRef(null)
  const scene = scenes[index]

  const choose = (next, focus = false) => {
    const i = (next + scenes.length) % scenes.length
    setIndex(i)
    const url = new URL(window.location.href)
    url.searchParams.set("scene", scenes[i].id)
    url.hash = ""
    window.history.replaceState(null, "", url)
    if (focus) strip.current.children[i].focus({ preventScroll: true })
  }

  // Direct links can also select an item off the right edge of the mobile strip.
  useLayoutEffect(() => {
    const item = strip.current.children[index].getBoundingClientRect()
    const rail = strip.current.getBoundingClientRect()
    if (item.left < rail.left + 4) strip.current.scrollLeft += item.left - rail.left - 4
    if (item.right > rail.right - 4) strip.current.scrollLeft += item.right - rail.right + 4
  }, [index])

  const onKey = (e) => {
    const keys = {
      ArrowDown: index + 1, ArrowRight: index + 1, ArrowUp: index - 1, ArrowLeft: index - 1,
      Home: 0, End: scenes.length - 1,
    }
    if (!(e.key in keys)) return
    e.preventDefault()
    choose(keys[e.key], true)
  }

  return (
    <section className="comparison wrap" aria-labelledby="graphics-title">
      <div className="graphics-heading">
        <h1 className="section-title is-visible" id="graphics-title">Graphics comparison</h1>
        <a className="pill" href="#performance">Frame rates <span aria-hidden="true">↓</span></a>
      </div>
      <p className="guide">Drag the divider or use the arrow keys to compare the same moment before and after the update.</p>
      <div className="gallery">
        <figure>
          <SplitView key={scene.id} scene={scene} split={split} setSplit={setSplit} />
          <figcaption>
            <div className="scene-info">
              <div aria-live="polite" aria-atomic="true">
                <div className="stage-title">{scene.title} <small>{index + 1} / {scenes.length}</small></div>
                <div className="scene-time">{scene.time}</div>
              </div>
              <SceneControls choose={choose} index={index}>
                <button type="button" className="round" aria-label="Enlarge comparison" title="Enlarge comparison"
                  onClick={() => { setExpanded(true); dialog.current.showModal() }}>
                  <svg width="19" height="19" viewBox="0 0 20 20" fill="none" stroke="currentColor" strokeWidth="1.8" aria-hidden="true">
                    <path d="M2 8V2h6M12 2h6v6M18 12v6h-6M8 18H2v-6" />
                  </svg>
                </button>
              </SceneControls>
            </div>
            <p>{scene.detail}</p>
            <FrameLinks scene={scene} />
          </figcaption>
        </figure>
        <div className="scene-list" role="radiogroup" aria-label="Choose a scene" ref={strip} onKeyDown={onKey}>
          {scenes.map((s, i) => (
            <button key={s.id} type="button" role="radio" aria-checked={index === i} tabIndex={index === i ? 0 : -1}
              onClick={() => choose(i)}>
              <img width="192" height="108" src={`./shots/${s.id}-thumb.webp`} alt="" />
              {s.title}
            </button>
          ))}
        </div>
      </div>
      <p className="capture-note">
        Both builds use the original game art, car, camera and weather. The right side shows lighting changes
        from different stages of <a href={`${REPO}/pull/797`}>PR #797</a>. Pedestrians, animations and exposure can vary between captures.
        The timing runs below were recorded separately.
      </p>
      <dialog className="expanded" ref={dialog} aria-label={`${scene.title} at full resolution`} onClose={() => setExpanded(false)}>
        <div className="scene-info">
          <div>
            <div className="stage-title" aria-live="polite">{scene.title}</div>
            <FrameLinks scene={scene} />
          </div>
          <SceneControls choose={choose} index={index}>
            <button type="button" className="round" aria-label="Close comparison" onClick={() => dialog.current.close()}>×</button>
          </SceneControls>
        </div>
        {expanded && <SplitView key={scene.id} scene={scene} split={split} setSplit={setSplit} expanded />}
      </dialog>
    </section>
  )
}

function Graphics() {
  useInitialFragment()
  return (
    <>
      <a className="skip-link" href="#main">Skip to content</a>
      <Header page="graphics" />
      <main id="main" className="graphics" tabIndex={-1}>
        <Gallery />
        <DriveResults />
      </main>
      <Footer page="graphics" />
    </>
  )
}

createRoot(document.getElementById("root")).render(
  <React.StrictMode><Graphics /></React.StrictMode>,
)
