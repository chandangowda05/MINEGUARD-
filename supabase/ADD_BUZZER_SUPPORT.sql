-- ============================================================================
-- MINEGUARD - STEP 6: 3-PIN ACTIVE-LOW BUZZER SUPPORT + SINGLE HARDWARE CLEANUP
-- Run this in Supabase SQL Editor:
-- https://supabase.com/dashboard/project/nfmziyqvklujuauostug/sql
-- ============================================================================

-- 1. Add remote buzzer control column to helmets (Control Room -> ESP32)
ALTER TABLE helmets
  ADD COLUMN IF NOT EXISTS buzzer_active BOOLEAN NOT NULL DEFAULT FALSE;

-- 2. Add buzzer telemetry state & MQ-135 Air Quality column to sensor_readings
ALTER TABLE sensor_readings
  ADD COLUMN IF NOT EXISTS buzzer_active BOOLEAN NOT NULL DEFAULT FALSE;

ALTER TABLE sensor_readings
  ADD COLUMN IF NOT EXISTS mq135_raw FLOAT;

-- 3. Remove duplicate / extra dummy devices & workers (keep only 1 hardware)
DELETE FROM helmets WHERE id <> 'a1111111-1111-1111-1111-111111111111';
DELETE FROM workers WHERE id <> 'b1111111-1111-1111-1111-111111111111';

-- 4. Ensure helmets, sensor_readings & alerts allow anon + authenticated read/update
DROP POLICY IF EXISTS "Public anon access on helmets" ON helmets;
CREATE POLICY "Public anon access on helmets"
  ON helmets FOR ALL TO anon, authenticated USING (true) WITH CHECK (true);

DROP POLICY IF EXISTS "Public anon access on sensor_readings" ON sensor_readings;
CREATE POLICY "Public anon access on sensor_readings"
  ON sensor_readings FOR ALL TO anon, authenticated USING (true) WITH CHECK (true);

DROP POLICY IF EXISTS "Public anon access on alerts" ON alerts;
CREATE POLICY "Public anon access on alerts"
  ON alerts FOR ALL TO anon, authenticated USING (true) WITH CHECK (true);

-- 5. Reset HLMT-101 buzzer state to standby & resolve old stale alerts
UPDATE helmets
  SET buzzer_active = FALSE
  WHERE id = 'a1111111-1111-1111-1111-111111111111';

UPDATE alerts
  SET resolved = TRUE, acknowledged = TRUE
  WHERE resolved = FALSE;
