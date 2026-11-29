import ScreenHeader from '../components/ScreenHeader.jsx'
import SliderCard from '../components/SliderCard.jsx'
import Toast from '../components/Toast.jsx'
import { useToast } from '../hooks/useToast.js'

// TODO: sample account until sign-in exists, then use the signed-in user
const SAMPLE_USER = {
  name: 'Charlie Brown',
  username: 'charliebrown',
  email: 'charlie.brown@example.com',
}

const FIELDS = [
  { id: 'name', label: 'Name' },
  { id: 'username', label: 'Username' },
  { id: 'email', label: 'Email' },
]

// The signed-in person's details
function ProfileScreen({ play }) {
  const [loggedOutAt, showLogout] = useToast()

  return (
    <section className="screen settings-screen">
      <ScreenHeader title="Profile" />

      <div className="settings-grid profile-grid">
        {/* Left column on wide screens, like the connection card in Settings */}
        <div className="settings-side">
          <div className="card profile-card">
            <h2>Personal information</h2>

            <dl className="profile-details">
              {FIELDS.map(({ id, label }) => (
                <div key={id}>
                  <dt>{label}</dt>
                  <dd>{SAMPLE_USER[id]}</dd>
                </div>
              ))}
            </dl>
          </div>

          {/* TODO: there are no accounts yet, so this only shows a notice */}
          <button className="outline-button" onClick={showLogout}>
            Log out
          </button>
        </div>

        <SliderCard
          label="Daily play goal"
          display={`${play.goalHours} h`}
          hint="Used for the hours played bar on Analytics."
          value={play.goalHours}
          min={0.5}
          max={12}
          step={0.5}
          onChange={play.setGoalHours}
        />
      </div>

      <Toast shownAt={loggedOutAt}>Logging out isn't available yet</Toast>
    </section>
  )
}

export default ProfileScreen
