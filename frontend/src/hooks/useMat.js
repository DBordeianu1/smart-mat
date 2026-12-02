import { useEffect, useRef, useState } from 'react'
import { loadJSON, saveJSON } from '../storage'

const SETTINGS_KEY = 'smartmat.matSettings'
const WIFI_KEY = 'smartmat.wifiIP'

// Commands for the Home buttons, in order: Blue, Green, Yellow and Red Zone
const BUTTON_COMMANDS = ['W', 'S', 'F', 'P']

function clampPercent(value) {
  return Math.min(100, Math.max(0, Math.round(Number(value) || 0)))
}

// Connection to the smart mat over WiFi via WebSocket.
// Each message either way is one command or report, like "V60" or "POWER:1".
export function useMat() {
  const [connected, setConnected] = useState(false)
  const [connecting, setConnecting] = useState(false)
  const [busy, setBusy] = useState(false)
  const [demoMode, setDemoMode] = useState(false)
  const [error, setError] = useState('')
  const [powerOn, setPowerOn] = useState(false)
  // 'default', 'game' or 'calm'. Never saved, so it always starts on default.
  const [mode, setModeState] = useState('default')

  const [volume, setVolumeState] = useState(
    () => loadJSON(SETTINGS_KEY, {}).volume ?? 60
  )
  const [brightness, setBrightnessState] = useState(
    () => loadJSON(SETTINGS_KEY, {}).brightness ?? 80
  )

  // Reported by the mat
  const [matModel, setMatModel] = useState(null)
  const [battery, setBattery] = useState(null)
  const [playing, setPlaying] = useState(false)

  const wsRef = useRef(null)

  useEffect(() => {
    saveJSON(SETTINGS_KEY, { volume, brightness })
  }, [volume, brightness])

  function resetMatState() {
    setModeState('default')
    setPowerOn(false)
    setConnected(false)
    setMatModel(null)
    setBattery(null)
    setPlaying(false)
  }

  // Send one command line (no-op in Demo Mode or when disconnected)
  function send(command) {
    if (!wsRef.current || wsRef.current.readyState !== WebSocket.OPEN) return

    try {
      wsRef.current.send(command + '\n')
    } catch (err) {
      console.error(err)
      setError('Failed to send command to the mat.')
    }
  }

  // Handle one line reported by the mat
  function handleLine(line) {
    const [key, value] = line.split(':')

    switch (key) {
      case 'MODEL':
        setMatModel(value)
        break
      case 'POWER':
        setPowerOn(value === '1')
        if (value !== '1') setModeState('default')
        break
      case 'BAT':
        setBattery(clampPercent(value))
        break
      case 'VOL':
        setVolumeState(clampPercent(value))
        break
      case 'PLAY':
        setPlaying(value === '1')
        break
    }
  }

  // Close the WebSocket connection
  function closeWebSocket() {
    try {
      if (wsRef.current) {
        wsRef.current.close()
      }
    } catch (err) {
      console.error(err)
    } finally {
      wsRef.current = null
    }
  }

  // Connect the mat using WiFi WebSocket
  async function connect() {
    setConnecting(true)
    setError('')

    let ipAddress = loadJSON(WIFI_KEY, {}).ip || ''
    ipAddress = prompt('Enter the mat\'s IP address or hostname:', ipAddress)

    if (!ipAddress) {
      setConnecting(false)
      return
    }

    try {
      // Save the IP for next time
      saveJSON(WIFI_KEY, { ip: ipAddress })

      // Construct WebSocket URL
      const wsURL = `ws://${ipAddress}:8080`
      wsRef.current = new WebSocket(wsURL)

      wsRef.current.onopen = () => {
        // Put the mat back in its default mode (it may still be in another
        // from an earlier visit), send the saved settings, then ask it to
        // report itself (including whether it is on)
        send('X')
        setModeState('default')
        send(`V${volume}`)
        send(`B${brightness}`)
        send('?')

        setPowerOn(false)
        setDemoMode(false)
        setConnected(true)
      }

      wsRef.current.onmessage = (event) => {
        // The mat sends one report per message, with no newline
        handleLine(event.data.trim())
      }

      wsRef.current.onerror = () => {
        setError('Could not connect to the mat. Check the IP address and try again.')
      }

      wsRef.current.onclose = () => {
        resetMatState()
        setError('The mat was disconnected.')
      }

      // Timeout if connection takes too long
      await new Promise((resolve, reject) => {
        const timeout = setTimeout(() => {
          if (wsRef.current?.readyState !== WebSocket.OPEN) {
            reject(new Error('Connection timeout'))
          } else {
            resolve()
          }
        }, 5000)

        const checkConnection = setInterval(() => {
          if (wsRef.current?.readyState === WebSocket.OPEN) {
            clearInterval(checkConnection)
            clearTimeout(timeout)
            resolve()
          }
        }, 100)
      })

    } catch (err) {
      console.error(err)
      setError('Could not connect to the mat. Check the IP address and try again.')
      closeWebSocket()
      resetMatState()
    } finally {
      setConnecting(false)
    }
  }

  // Disconnect the mat
  function disconnect() {
    setBusy(true)
    setError('')

    send('X')
    closeWebSocket()
    resetMatState()

    setBusy(false)
  }

  // Toggle Demo Mode
  function toggleDemoMode() {
    if (connected || busy || connecting) return

    setDemoMode(!demoMode)
    setModeState('default')
    setPowerOn(false)
    setError('')
  }

  // Mat actions

  // Home buttons 1-4, each a sound with its own light colour
  function pressButton(number) {
    send(BUTTON_COMMANDS[number - 1])
  }

  // The mat has no single mode command: game mode is G1/G0 and calm mode is
  // C1/C0. Leave the old mode first, since game mode takes over the lights.
  function setMode(next) {
    if (next === mode) return

    if (mode === 'game') send('G0')
    if (mode === 'calm') send('C0')
    if (next === 'game') send('G1')
    if (next === 'calm') send('C1')
    // Leaving game mode doesn't flash by itself, but C0 does
    if (mode === 'game' && next === 'default') send('C0')
    setModeState(next)
  }

  // The mat keeps its own on/off state and reports it back as POWER. While
  // it is off it ignores buttons, modes and pads. Turning it on doesn't light
  // anything by itself; turning it off switches everything off.
  function togglePower() {
    send(powerOn ? 'O0' : 'O1')
    setPowerOn(!powerOn)

    if (powerOn) {
      setModeState('default')
    } else {
      // A mode picked while the mat was off was ignored, so send it now
      if (mode === 'game') send('G1')
      if (mode === 'calm') send('C1')
    }
  }

  function dismissError() {
    setError('')
  }

  function setVolume(value) {
    setVolumeState(value)
    send(`V${value}`)
  }

  function setBrightness(value) {
    setBrightnessState(value)
    send(`B${value}`)
  }

  // Cleanup on unmount
  useEffect(() => {
    return () => {
      closeWebSocket()
    }
  }, [])

  return {
    connected,
    connecting,
    busy,
    demoMode,
    live: connected || demoMode,
    error,
    dismissError,
    powerOn,
    mode,
    setMode,
    volume,
    brightness,
    matModel,
    battery,
    playing,
    connect,
    disconnect,
    toggleDemoMode,
    pressButton,
    togglePower,
    setVolume,
    setBrightness,
  }
}
