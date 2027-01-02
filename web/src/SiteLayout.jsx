import { useEffect, useLayoutEffect, useRef, useState } from "react"
import { useScrolled } from "./hooks.js"

export const REPO = "https://github.com/EliasFD3S/openslrr"

// On a direct link, the browser may look for the fragment before React mounts it.
export function useInitialFragment() {
  useLayoutEffect(() => {
    const id = window.location.hash.slice(1)
    if (id) document.getElementById(id)?.scrollIntoView({ behavior: "instant" })
  }, [])
}

export function Header({ page = "home" }) {
  const [open, setOpen] = useState(false)
  const menu = useRef(null)
  const home = page === "home"
  const base = home ? "./" : "../"
  const section = home ? "#" : "../#"
  const scrolled = useScrolled(40)
  useEffect(() => {
    if (!open) return
    const onKey = (e) => {
      if (e.key !== "Escape") return
      setOpen(false)
      menu.current?.focus()
    }
    window.addEventListener("keydown", onKey)
    return () => window.removeEventListener("keydown", onKey)
  }, [open])
  const close = () => setOpen(false)
  return (
    <header className={`topbar ${!home || scrolled || open ? "is-solid" : ""}`}>
      <div className="topbar-inner">
        <a className="brand" href={home ? "#top" : base} onClick={close} aria-label={home ? "OpenSLRR, back to top" : "OpenSLRR engine home"}>
          <img src={`${base}img/logo.png`} alt="" width="96" height="46" />
        </a>
        <button
          ref={menu}
          className="menu-toggle"
          aria-expanded={open}
          aria-controls="site-nav"
          onClick={() => setOpen(!open)}
        >
          {open ? "Close" : "Menu"}
        </button>
        <nav id="site-nav" className={open ? "nav is-open" : "nav"} aria-label="Main">
          <a href={`${section}trailer`} onClick={close}>Trailer</a>
          <a href={`${section}features`} onClick={close}>Features</a>
          <a href={`${section}screens`} onClick={close}>Screenshots</a>
          <a href={`${base}graphics/`} aria-current={page === "graphics" ? "page" : undefined} onClick={close}>Graphics</a>
          <a href={`${section}download`} onClick={close}>Download</a>
          <a href={`${base}launcher/`} aria-current={page === "launcher" ? "page" : undefined} onClick={close}>Launcher</a>
          <a href={`${base}docs/`}>Documentation</a>
          <a href={REPO} target="_blank" rel="noreferrer">GitHub</a>
        </nav>
      </div>
    </header>
  )
}

export function Footer({ page = "home" }) {
  const base = page === "home" ? "./" : "../"
  const docs = `${base}docs/`
  return (
    <footer className="bottombar">
      <div className="wrap footer-inner">
        <nav className="footer-nav" aria-label="Footer">
          {page !== "home" && <a href={base}>Engine home</a>}
          {page !== "graphics" && <a href={`${base}graphics/`}>Compare graphics</a>}
          {page !== "launcher" && <a href={`${base}launcher/`}>Launcher</a>}
          <a href={docs}>Documentation</a>
          <a href={`${docs}#/changelog`}>Changelog</a>
          <a href={REPO} target="_blank" rel="noreferrer">GitHub</a>
          <a href={`${REPO}/issues`} target="_blank" rel="noreferrer">Report an issue</a>
        </nav>
        <p>
          The OpenSLRR engine is a fan project released under <a href={`${REPO}/blob/main/LICENSE`}>GPL-3.0-only</a>. It is not affiliated with or endorsed by the
          publishers or developers of Street Legal Racing: Redline, and it needs your own copy of the game.
        </p>
      </div>
    </footer>
  )
}
