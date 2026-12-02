import { useEffect, useRef, useState } from 'react'
import InfoBanner from '../components/InfoBanner.jsx'
import ScreenHeader from '../components/ScreenHeader.jsx'
import Toast from '../components/Toast.jsx'
import {
  SoundIcon,
  SunIcon,
  WhistleIcon,
  ZapIcon,
} from '../components/Icons.jsx'
import { useToast } from '../hooks/useToast.js'

// The mat's control plane
function HomeScreen({ mat }) {
  const [sent, setSent] = useState(null)
  const sentTimer = useRef(null)
  const [offAt, showOff] = useToast()

  useEffect(() => () => clearTimeout(sentTimer.current), [])

  // Game mode is for the dog, so the buttons are locked while it is running
  const playingGame = mat.live && mat.powerOn && mat.mode === 'game'

  // Briefly confirm one-shot actions on their card. While the mat is off,
  // nothing is sent and a popup says to turn it on first.
  function runOnce(id) {
    if (!mat.powerOn) {
      showOff()
      return
    }

    mat.pressButton(id)
    setSent(id)
    clearTimeout(sentTimer.current)
    sentTimer.current = setTimeout(() => setSent(null), 1500)
  }

  // Each button triggers its own response on the mat
  const actions = [
    { id: 1, label: 'Blue Zone', icon: <WhistleIcon />, description: 'Whistle with blue lights' },
    { id: 2, label: 'Green Zone', icon: <SoundIcon />, description: 'Chime with green lights' },
    { id: 3, label: 'Yellow Zone', icon: <SunIcon />, description: 'Double beep with yellow lights' },
    { id: 4, label: 'Red Zone', icon: <ZapIcon />, description: 'Tune with red lights' },
  ]

  return (
    <section className="screen home-screen">
      <img
        className="home-background"
        src="/faded-logo-light.png"
        alt=""
        aria-hidden="true"
      />

      <ScreenHeader title="Home">
        <div className="header-pills">
          <ConnectionPill mat={mat} />
          <button
            className={`pill pill-power ${mat.powerOn ? 'pill-power-off' : 'pill-power-on'}`}
            disabled={!mat.live}
            onClick={mat.togglePower}
          >
            {mat.powerOn ? 'Turn Off' : 'Turn On'}
          </button>
        </div>
      </ScreenHeader>

      {!mat.live && (
        <InfoBanner id="connect">
          Connect the mat or try Demo Mode in Settings to use these controls.
        </InfoBanner>
      )}

      {playingGame && (
        <InfoBanner id="game">
          Game Mode is on. It's the dog's turn to play!
        </InfoBanner>
      )}

      <div className="action-grid">
        {actions.map(action => (
          <button
            key={action.id}
            className="action-card"
            disabled={!mat.live || playingGame}
            onClick={() => runOnce(action.id)}
          >
            <span className="action-content">
              <span className="action-icon-area">
                <span className="action-icon">{action.icon}</span>
              </span>
              <span className="action-label">{action.label}</span>
              <span className="action-description" aria-live="polite">
                {sent === action.id ? 'Playing…' : action.description}
              </span>
            </span>
          </button>
        ))}
      </div>

      <Toast shownAt={offAt}>The mat is off, turn it on</Toast>
    </section>
  )
}

function ConnectionPill({ mat }) {
  if (mat.connected) {
    return <span className="pill pill-connected">Connected</span>
  }

  if (mat.demoMode) {
    return <span className="pill pill-demo">Demo Mode</span>
  }

  return (
    <button
      className="pill pill-connect"
      onClick={mat.connect}
      disabled={mat.connecting}
    >
      {mat.connecting ? 'Connecting…' : 'Connect mat'}
    </button>
  )
}

export default HomeScreen
