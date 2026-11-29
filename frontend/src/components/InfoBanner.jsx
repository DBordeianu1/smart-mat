import { useState } from 'react'
import { CloseIcon, InfoIcon } from './Icons.jsx'
import { loadJSON, saveJSON } from '../storage.js'

const BANNER_KEY = 'smartmat.dismissedBanners'

// Dismissals only count for the version of the app they were made in
function loadDismissed() {
  const saved = loadJSON(BANNER_KEY, {})
  return saved.build === __BUILD_ID__ ? saved.ids : {}
}

// Full-width information banner. Each banner id is dismissed on its own and
// stays dismissed until the app is updated.
function InfoBanner({ id, children }) {
  const [dismissed, setDismissed] = useState(loadDismissed)

  if (dismissed[id]) return null

  function dismiss() {
    // Read again, so another banner's dismissal isn't overwritten
    const ids = { ...loadDismissed(), [id]: true }
    setDismissed(ids)
    saveJSON(BANNER_KEY, { build: __BUILD_ID__, ids })
  }

  return (
    <div className="info-banner" role="status">
      <InfoIcon />
      <span className="info-banner-text">{children}</span>
      <button
        className="info-banner-close"
        aria-label="Dismiss message"
        onClick={dismiss}
      >
        <CloseIcon />
      </button>
    </div>
  )
}

export default InfoBanner
