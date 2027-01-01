import { useState } from "react"
import { REPO } from "../SiteLayout.jsx"
import drive from "../drive.json"

const sides = ["before", "after"]
const targets = Object.keys(drive.before.whole.met)
const replaySeconds = drive.before.frameMsPerSecond.length
const warmStart = drive.skippedFrames / drive.simulationHz
const number = (n) => n.toLocaleString("en-US")
const fixed = (n) => n.toFixed(2)

function Metric({ before, after, label, unit }) {
  const delta = (after / before - 1) * 100
  const better = unit === "ms" ? delta < 0 : delta > 0
  return (
    <div className="stat">
      <div className="stat-label">{label}</div>
      <div className="stat-value">{fixed(after)} <small>{unit}</small></div>
      <div className="delta">
        Before {fixed(before)}
        <strong className={better ? "quicker" : "slower"}>{delta > 0 ? "+" : ""}{delta.toFixed(1)}%</strong>
      </div>
    </div>
  )
}

// A replay second covers 60 frames regardless of how long they took to render.
function FrameTimes({ start }) {
  const [cursor, setCursor] = useState(29)
  const second = Math.max(cursor, start)
  const duration = replaySeconds - start
  const series = sides.map((side) => drive[side].frameMsPerSecond.slice(start))
  const step = Math.ceil(Math.max(...series.flat()) / 4)
  const x = (i) => (i + 0.5) / duration * 100
  const y = (ms) => 100 - ms / (4 * step) * 100
  const before = fixed(drive.before.frameMsPerSecond[second])
  const after = fixed(drive.after.frameMsPerSecond[second])

  const inspect = (e) => {
    if (e.pointerType !== "mouse" || e.buttons) return
    const rect = e.currentTarget.getBoundingClientRect()
    const index = Math.floor((e.clientX - rect.left) / rect.width * duration)
    setCursor(Math.max(start, Math.min(replaySeconds - 1, start + index)))
  }

  return (
    <div className="plate timing">
      <div className="plot-header">
        <h3>Frame time</h3>
        <div className="plot-key">
          <span>{second}–{second + 1} s</span>
          <span className="before">Before <b>{before} ms</b></span>
          <span className="after">After <b>{after} ms</b></span>
        </div>
      </div>
      <div className="plot">
        <div className="scale" aria-hidden="true">
          {[4, 3, 2, 1, 0].map((n) => <span key={n}>{step * n}{n === 4 && " ms"}</span>)}
        </div>
        <div className="traces">
          <svg viewBox="0 0 100 100" preserveAspectRatio="none" aria-hidden="true">
            {[0, 25, 50, 75, 100].map((v) => <line key={v} x1="0" x2="100" y1={v} y2={v} />)}
            {series.map((data, i) => (
              <polyline key={sides[i]} className={sides[i]} points={data.map((ms, j) => `${x(j)},${y(ms)}`).join(" ")} />
            ))}
          </svg>
          <div className="cursor" style={{ left: `${x(second - start)}%` }} aria-hidden="true">
            {sides.map((side) => <span key={side} className={side} style={{ top: `${y(drive[side].frameMsPerSecond[second])}%` }} />)}
          </div>
          <input className="overlay-range" type="range" aria-label="Inspect frame time by replay second"
            aria-valuetext={`${second} to ${second + 1} seconds, before ${before} milliseconds, after ${after} milliseconds`}
            min={start} max={replaySeconds - 1} value={second}
            onPointerMove={inspect} onChange={(e) => setCursor(e.target.valueAsNumber)} />
        </div>
        <div className="ticks" aria-hidden="true">
          {Array.from({ length: duration / 15 + 1 }, (_, i) => <span key={i}>{start + i * 15} s</span>)}
        </div>
      </div>
      <p>Move across the graph or use the arrow keys to see the mean frame time for each replay second. Lower is faster.</p>
    </div>
  )
}

function FrameBudget({ period }) {
  const [target, setTarget] = useState("120")
  return (
    <div className="plate budget">
      <div className="plot-header">
        <h3>Frames on time</h3>
        <div role="group" className="choices" aria-label="Target frame rate">
          {targets.map((fps) => (
            <button type="button" key={fps} aria-label={`${fps} FPS`} aria-pressed={target === fps} onClick={() => setTarget(fps)}>
              {fps}
            </button>
          ))}
        </div>
      </div>
      <p>At {target} FPS, each frame has {fixed(1000 / target)} ms to finish.</p>
      <div className="frame-counts" aria-live="polite" aria-atomic="true">
        {sides.map((side) => {
          const { frames, met } = drive[side][period]
          const percent = met[target] / frames * 100
          return (
            <div key={side} className={`frame-count ${side}`}>
              <span>{side === "before" ? "Before" : "After"}</span>
              <div className="bar"><div style={{ width: `${percent}%` }} /></div>
              <b>{percent.toFixed(1)}%</b>
              <span>{number(met[target])} of {number(frames)}</span>
            </div>
          )
        })}
      </div>
    </div>
  )
}

const rows = [
  ["Frames", "frames", number],
  ["Elapsed time (s)", "elapsed_s", fixed],
  ["Mean FPS", "fps", fixed],
  ["1% low (FPS)", "low_1pct_fps", fixed],
  ["Mean frame (ms)", "mean_ms", fixed],
  ["95th percentile (ms)", "p95_ms", fixed],
  ["99th percentile (ms)", "p99_ms", fixed],
  ["Slowest frame (ms)", "worst_ms", fixed],
]

function Method({ period }) {
  return (
    <details className="method">
      <summary>Measurements and setup</summary>
      <div className="method-inner">
        <table>
          <caption>{period === "warm" ? "After warm-up" : "Full drive"}</caption>
          <thead>
            <tr>
              <th scope="col">Build</th>
              {sides.map((side) => (
                <th scope="col" key={side}>
                  {side === "before" ? "Before" : "After"}<br />
                  <a href={`${REPO}/commit/${drive[side].revision}`}>{drive[side].revision}</a>
                </th>
              ))}
            </tr>
          </thead>
          <tbody>
            {rows.map(([label, key, format]) => (
              <tr key={key}>
                <th scope="row">{label}</th>
                {sides.map((side) => <td key={side}>{format(drive[side][period][key])}</td>)}
              </tr>
            ))}
          </tbody>
        </table>
        <div>
          <p>Both builds replayed the same minute in a Baiern CoupeSport at 13:00 with scattered clouds, traffic at 0.6 and seed 3.
            The replay advanced {drive.simulationHz} frames per simulated second. The runs matched at all {drive.checkpoints} checkpoints.</p>
          <p>We ran each build once in windowed mode on Windows with profiling on and 2× MSAA requested. Timing excludes loading.
            Warm results skip the first {number(drive.skippedFrames)} frames ({warmStart} seconds of replay).
            These runs predate the last mesh cache and rotation changes in <a href={`${REPO}/pull/797`}>PR #797</a>.</p>
          <p>The 1% low converts the mean time of the slowest 1% of frames to FPS.
            The 99th percentile is the time within which 99% of frames finished.</p>
          <a href={`${REPO}/blob/pages/web/src/drive.json`}>View the measurements on GitHub</a>
        </div>
      </div>
    </details>
  )
}

export default function DriveResults() {
  const [period, setPeriod] = useState("whole")
  const before = drive.before[period]
  const after = drive.after[period]
  return (
    <section className="wrap performance" id="performance" aria-labelledby="drive-title">
      <div className="graphics-heading">
        <h2 id="drive-title" className="section-title is-visible">Valo City frame rates</h2>
        <div role="group" className="choices" aria-label="Replay interval">
          <button type="button" aria-pressed={period === "whole"} onClick={() => setPeriod("whole")}>Full drive</button>
          <button type="button" aria-pressed={period === "warm"} onClick={() => setPeriod("warm")}>After warm-up</button>
        </div>
      </div>
      <p className="guide">RTX 4060 Laptop GPU · 1920 × 1080 · Vulkan · VSync off · One daylight run per build</p>
      <div className="metrics" aria-live="polite" aria-atomic="true">
        <Metric label="Average frame rate" unit="FPS" before={before.fps} after={after.fps} />
        <Metric label="1% low" unit="FPS" before={before.low_1pct_fps} after={after.low_1pct_fps} />
        <Metric label="99th percentile frame time" unit="ms" before={before.p99_ms} after={after.p99_ms} />
      </div>
      <p className="observation">
        The update raised average FPS across the drive. After warm-up, the 1% low fell
        from {fixed(drive.before.warm.low_1pct_fps)} to {fixed(drive.after.warm.low_1pct_fps)} FPS.
      </p>
      <FrameTimes start={period === "warm" ? warmStart : 0} />
      <FrameBudget period={period} />
      <Method period={period} />
    </section>
  )
}
