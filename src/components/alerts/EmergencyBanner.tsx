import { AlertTriangle, CheckCircle, Volume2, VolumeX, ArrowRight } from 'lucide-react';
import { Link } from 'react-router-dom';
import { useRealtimeAlerts } from '../../hooks/useRealtimeAlerts';
import { useAppContext } from '../../context/AppContext';

export default function EmergencyBanner() {
  const { alerts, resolveAlert, acknowledgeAlert } = useRealtimeAlerts();
  const { alertSoundEnabled, toggleAlertSound } = useAppContext();

  // Prioritize active CRITICAL / EMERGENCY_SOS, otherwise surface active HIGH/MEDIUM warnings
  const activeAlert =
    alerts.find((a) => !a.resolved && (a.severity === 'CRITICAL' || a.alert_type === 'EMERGENCY_SOS')) ||
    alerts.find((a) => !a.resolved && (a.severity === 'HIGH' || a.severity === 'MEDIUM'));

  if (!activeAlert) return null;

  const isCritical = activeAlert.severity === 'CRITICAL' || activeAlert.alert_type === 'EMERGENCY_SOS';

  return (
    <div
      className={`relative z-50 flex items-center justify-between gap-4 px-6 py-2.5 border-b shadow-xl ${
        isCritical
          ? 'bg-gradient-to-r from-rose-950 via-red-950 to-rose-900 border-rose-500 shadow-rose-950/80 animate-pulse'
          : 'bg-gradient-to-r from-amber-950 via-orange-950 to-amber-900 border-amber-500 shadow-amber-950/60'
      }`}
    >
      <div className="flex items-center gap-3.5 min-w-0">
        <div
          className={`flex h-8 w-8 shrink-0 items-center justify-center rounded-lg text-white ${
            isCritical
              ? 'bg-rose-600 shadow-[0_0_12px_rgba(225,29,72,0.8)]'
              : 'bg-amber-600 shadow-[0_0_12px_rgba(217,119,6,0.7)]'
          }`}
        >
          <AlertTriangle className={`h-4 w-4 ${isCritical ? 'animate-bounce' : ''}`} />
        </div>
        <div className="min-w-0">
          <div className="flex items-center gap-2">
            <span
              className={`font-black text-xs sm:text-sm tracking-wider uppercase ${
                isCritical ? 'text-rose-100' : 'text-amber-100'
              }`}
            >
              {isCritical
                ? '🚨 CRITICAL EMERGENCY ALERT'
                : `⚠️ ${activeAlert.alert_type.replace(/_/g, ' ')} WARNING`}
            </span>
            <span
              className={`text-[10px] font-bold uppercase px-2 py-0.5 rounded font-mono border ${
                isCritical
                  ? 'bg-rose-500/20 text-rose-300 border-rose-500/40'
                  : 'bg-amber-500/20 text-amber-300 border-amber-500/40'
              }`}
            >
              {activeAlert.helmet?.helmet_code || 'HLMT-101'}
            </span>
          </div>
          <p
            className={`text-xs truncate mt-0.5 font-medium ${
              isCritical ? 'text-rose-200/90' : 'text-amber-200/90'
            }`}
          >
            {activeAlert.description}
            {activeAlert.worker?.full_name ? ` • Worker: ${activeAlert.worker.full_name}` : ''}
          </p>
        </div>
      </div>

      <div className="flex items-center gap-2 shrink-0">
        <button
          onClick={toggleAlertSound}
          className={`p-1.5 rounded-lg transition-colors ${
            isCritical
              ? 'bg-rose-900/60 hover:bg-rose-800 text-rose-300'
              : 'bg-amber-900/60 hover:bg-amber-800 text-amber-300'
          }`}
          title={alertSoundEnabled ? 'Mute Siren' : 'Enable Siren'}
        >
          {alertSoundEnabled ? <Volume2 className="h-4 w-4" /> : <VolumeX className="h-4 w-4" />}
        </button>

        {!activeAlert.acknowledged && (
          <button
            onClick={() => acknowledgeAlert(activeAlert.id)}
            className={`rounded-lg px-3 py-1.5 text-xs font-semibold text-white transition-colors ${
              isCritical ? 'bg-rose-800/80 hover:bg-rose-700' : 'bg-amber-800/80 hover:bg-amber-700'
            }`}
          >
            Acknowledge
          </button>
        )}

        <button
          onClick={() => resolveAlert(activeAlert.id)}
          className="flex items-center gap-1 rounded-lg bg-emerald-600 hover:bg-emerald-500 px-3 py-1.5 text-xs font-bold text-white shadow-md shadow-emerald-950 transition-colors"
        >
          <CheckCircle className="h-3.5 w-3.5" />
          Resolve
        </button>

        <Link
          to="/alerts"
          className={`hidden sm:flex items-center gap-1 rounded-lg border px-2.5 py-1.5 text-xs font-medium transition-colors ${
            isCritical
              ? 'bg-rose-950/80 border-rose-700/50 hover:bg-rose-900 text-rose-200'
              : 'bg-amber-950/80 border-amber-700/50 hover:bg-amber-900 text-amber-200'
          }`}
        >
          <span>View</span>
          <ArrowRight className="h-3 w-3" />
        </Link>
      </div>
    </div>
  );
}
