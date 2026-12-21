-- ============================================================================
-- Schema Supabase (PostgreSQL) cho Câu 3 - Hệ thống BLE Mesh
-- Hướng dẫn: Copy toàn bộ file này vào Supabase SQL Editor và nhấn RUN.
-- ============================================================================

create table if not exists public.mesh_sensor_readings (
    id                bigserial primary key,
    device_id         text not null,
    src_addr          text not null,
    recorded_at       text not null,
    seq_num           integer not null,
    temp_c            double precision,
    hum_pct           double precision,
    sensor_valid      integer not null default 1,
    temp_alert        integer not null default 0,
    filter_mode       integer not null default 1,
    comp_mode         integer not null default 2,
    sec_mode          integer not null default 1,
    wire_bytes        integer not null default 8,
    raw_bytes         integer not null default 19,
    segments          integer not null default 1,
    relayed           integer not null default 0,
    decrypt_us        integer not null default 0,
    plr_pct           double precision not null default 0,
    created_server_at timestamptz not null default now()
);

create table if not exists public.mesh_eval_logs (
    id                bigserial primary key,
    device_id         text not null,
    src_addr          text not null,
    recorded_at       text not null,
    avg_power_mw      double precision not null default 0,
    energy_per_pkt_uj integer not null default 0,
    total_energy_mj   integer not null default 0,
    delay_avg_ms      integer not null default 0,
    delay_max_ms      integer not null default 0,
    plr_pct           double precision not null default 0,
    comp_save_pct     double precision not null default 0,
    sec_ok            integer not null default 0,
    auth_fail         integer not null default 0,
    replay_drop       integer not null default 0,
    created_server_at timestamptz not null default now()
);

grant usage on schema public to anon, authenticated;
grant all on table public.mesh_sensor_readings to anon, authenticated;
grant all on table public.mesh_eval_logs to anon, authenticated;
grant usage, select on all sequences in schema public to anon, authenticated;

alter table public.mesh_sensor_readings enable row level security;
alter table public.mesh_eval_logs       enable row level security;

drop policy if exists "allow_mesh_sensor_readings_all" on public.mesh_sensor_readings;
create policy "allow_mesh_sensor_readings_all"
    on public.mesh_sensor_readings for all to anon, authenticated
    using (true) with check (true);

drop policy if exists "allow_mesh_eval_logs_all" on public.mesh_eval_logs;
create policy "allow_mesh_eval_logs_all"
    on public.mesh_eval_logs for all to anon, authenticated
    using (true) with check (true);

notify pgrst, 'reload schema';
