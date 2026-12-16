import { useEffect, useRef, useState } from 'react';
import { useRealtimeSensors } from './useRealtimeSensors';
import { useWorkerLocations } from './useWorkerLocations';
import { getThresholds } from '../services/settingsService';
import { getWorkers } from '../services/workerService';
import { createAlert, getActiveAlerts } from '../services/alertService';
import { supabase, isSupabaseConfigured } from '../services/supabase';
import { useAppContext } from '../context/AppContext';
import { DEFAULT_THRESHOLDS } from '../config/constants';
import type { AlertSeverity, AlertType, SensorThresholds, Worker } from '../types';
import { toast } from 'sonner';

interface ThresholdCheck {
  sensorKey: string;
  alertType: AlertType;
  value: number | null | undefined;
  warning: number;
  critical: number;
  unit: string;
  label: string;
}

const COOLDOWN_MS = 60000;

/**
 * Monitors live sensor readings against configured Warning and Critical
 * thresholds globally, creating Supabase alerts and toast notifications whenever
 * a reading crosses a threshold.
 */
export function useThresholdAlertMonitor() {
  const { demoMode } = useAppContext();
  const { latestReadings } = useRealtimeSensors();
  const { locations } = useWorkerLocations();

  const [thresholds, setThresholds] = useState<SensorThresholds>(DEFAULT_THRESHOLDS);
  const [workers, setWorkers] = useState<Worker[]>([]);

  // Track last alert timestamp and severity per helmet+sensor to prevent flooding
  const triggeredRef = useRef<Map<string, { severity: AlertSeverity; time: number }>>(new Map());

  useEffect(() => {
    if (!isSupabaseConfigured() || demoMode) {
      setThresholds(DEFAULT_THRESHOLDS);
      return;
    }

    let mounted = true;
    Promise.all([getThresholds(), getWorkers()])
      .then(([t, w]) => {
        if (!mounted) return;
        setThresholds(t);
        setWorkers(w);
      })
      .catch((err) => console.error('[MINEGUARD] Threshold monitor init error:', err));

    const handleUpdated = (e: Event) => {
      const custom = e as CustomEvent<SensorThresholds>;
      if (custom.detail) {
        setThresholds(custom.detail);
        triggeredRef.current.clear();
      }
    };
    window.addEventListener('mineguard:thresholds-updated', handleUpdated);

    const channel = supabase
      .channel(`threshold_sync_${Math.random().toString(36).slice(2, 8)}`)
      .on(
        'postgres_changes',
        { event: '*', schema: 'public', table: 'system_settings', filter: 'setting_key=eq.sensor_thresholds' },
        (payload) => {
          const val = (payload.new as { setting_value?: SensorThresholds })?.setting_value;
          if (val) {
            setThresholds({ ...DEFAULT_THRESHOLDS, ...val });
            triggeredRef.current.clear();
          }
        },
      )
      .subscribe();

    return () => {
      mounted = false;
      window.removeEventListener('mineguard:thresholds-updated', handleUpdated);
      supabase.removeChannel(channel);
    };
  }, [demoMode]);

  useEffect(() => {
    if (!isSupabaseConfigured() || demoMode || latestReadings.size === 0) return;

    const evaluateReadings = async () => {
      const now = Date.now();

      for (const [helmetId, reading] of latestReadings.entries()) {
        // Ignore stale readings older than 30s
        if (now - new Date(reading.created_at).getTime() > 30000) continue;

        const worker = workers.find((w) => w.assigned_helmet_id === helmetId);
        const loc = worker ? locations.get(worker.id) : null;

        const checks: ThresholdCheck[] = [
          {
            sensorKey: 'temp',
            alertType: 'HIGH_TEMPERATURE',
            value: reading.temperature,
            warning: thresholds.temperature_warning,
            critical: thresholds.temperature_critical,
            unit: '°C',
            label: 'DHT11 Temperature',
          },
          {
            sensorKey: 'humidity',
            alertType: 'HIGH_HUMIDITY',
            value: reading.humidity,
            warning: thresholds.humidity_warning,
            critical: thresholds.humidity_critical,
            unit: '% RH',
            label: 'DHT11 Humidity',
          },
          {
            sensorKey: 'mq2',
            alertType: 'HAZARDOUS_GAS',
            value: reading.mq3_raw,
            warning: thresholds.mq3_warning,
            critical: thresholds.mq3_critical,
            unit: 'Raw',
            label: 'MQ-2 Gas Sensor',
          },
          {
            sensorKey: 'mq7',
            alertType: 'CARBON_MONOXIDE',
            value: reading.mq7_ppm,
            warning: thresholds.mq7_warning,
            critical: thresholds.mq7_critical,
            unit: 'ppm',
            label: 'MQ-7 Carbon Monoxide',
          },
          {
            sensorKey: 'mq135',
            alertType: 'HAZARDOUS_GAS',
            value: reading.mq135_raw,
            warning: thresholds.mq135_warning ?? 2600,
            critical: thresholds.mq135_critical ?? 3600,
            unit: 'Raw',
            label: 'MQ-135 Air Quality',
          },
        ];

        for (const check of checks) {
          if (check.value === null || check.value === undefined) continue;
          const key = `${helmetId}-${check.sensorKey}`;

          const isCritical = check.value >= check.critical;
          const isWarning = !isCritical && check.value >= check.warning;

          if (!isCritical && !isWarning) {
            triggeredRef.current.delete(key);
            continue;
          }

          const targetSeverity: AlertSeverity = isCritical ? 'CRITICAL' : 'HIGH';
          const prev = triggeredRef.current.get(key);
          const escalated = prev && prev.severity !== 'CRITICAL' && targetSeverity === 'CRITICAL';

          if (prev && !escalated && now - prev.time < COOLDOWN_MS) {
            continue;
          }

          triggeredRef.current.set(key, { severity: targetSeverity, time: now });

          const levelWord = isCritical ? 'CRITICAL' : 'WARNING';
          const limitVal = isCritical ? check.critical : check.warning;
          const description = `${levelWord}: ${check.label} reached ${check.value} ${check.unit} (Threshold: ${limitVal} ${check.unit}).`;

          try {
            // Avoid duplicating an identical unresolved alert just posted by ESP32
            const activeAlerts = await getActiveAlerts();
            const recentDuplicate = activeAlerts.find(
              (a) =>
                a.helmet_id === helmetId &&
                a.alert_type === check.alertType &&
                a.severity === targetSeverity &&
                now - new Date(a.created_at).getTime() < 45000,
            );

            if (!recentDuplicate) {
              await createAlert({
                helmet_id: helmetId,
                worker_id: worker?.id ?? null,
                alert_type: check.alertType,
                severity: targetSeverity,
                description,
                latitude: loc?.latitude ?? 13.0161,
                longitude: loc?.longitude ?? 77.7036,
              });
            }

            if (isCritical) {
              toast.error(description);
            } else {
              toast.warning(description);
            }
          } catch (err) {
            console.error('[MINEGUARD] Failed creating threshold alert:', err);
          }
        }
      }
    };

    evaluateReadings();
  }, [latestReadings, thresholds, workers, locations, demoMode]);
}
