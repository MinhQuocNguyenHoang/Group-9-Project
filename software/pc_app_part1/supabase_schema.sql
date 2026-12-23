-- ============================================================================
-- Schema PostgreSQL / Supabase cho Đồ Án Môn Học 2026 - Mục F4 (Online nâng cao)
-- Hướng dẫn:
--   1. Tạo project miễn phí tại https://supabase.com
--   2. Mở mục "SQL Editor" -> dán toàn bộ file này và nhấn RUN
--   3. Vào Project Settings -> API -> copy "Project URL" và "anon public" key
--   4. Dán vào cửa sổ "CSDL & Cloud" trong pc_app.exe (hoặc file cloud_config.ini)
-- ============================================================================

create table if not exists public.sensor_readings (
    id                  bigserial primary key,
    record_uid          text unique not null,
    device_id           text not null,
    recorded_at         text not null,
    sample_id           integer not null,
    aht_temp            double precision,
    aht_hum             double precision,
    bmp_press           double precision,
    bmp_temp            double precision,
    bmp_alt             double precision,
    sample_period_ms    integer not null,
    ble_adv_interval_ms integer not null,
    filter_mode         integer not null,
    sensor_mask         integer not null,
    temp_alert          integer not null default 0,
    aht_ok              integer not null default 1,
    bmp_ok              integer not null default 1,
    payload_hex         text not null default '',
    payload_dec         text not null default '',
    created_server_at   timestamptz not null default now()
);

-- Tự động thêm cột nếu bảng sensor_readings đã được tạo từ phiên bản cũ
alter table public.sensor_readings
    add column if not exists payload_hex text not null default '';
alter table public.sensor_readings
    add column if not exists payload_dec text not null default '';

create index if not exists idx_sensor_readings_dev_time
    on public.sensor_readings (device_id, recorded_at desc);

create table if not exists public.system_events (
    id                  bigserial primary key,
    event_uid           text unique not null,
    device_id           text not null,
    created_at          text not null,
    level               text not null,
    message             text not null,
    created_server_at   timestamptz not null default now()
);

create index if not exists idx_system_events_dev_time
    on public.system_events (device_id, created_at desc);

-- Bật Row Level Security (RLS) và cấp quyền cho API key xác thực của ứng dụng
alter table public.sensor_readings enable row level security;
alter table public.system_events   enable row level security;

drop policy if exists "allow_api_sensor_readings_all" on public.sensor_readings;
create policy "allow_api_sensor_readings_all"
    on public.sensor_readings
    for all
    to anon, authenticated
    using (true)
    with check (true);

drop policy if exists "allow_api_system_events_all" on public.system_events;
create policy "allow_api_system_events_all"
    on public.system_events
    for all
    to anon, authenticated
    using (true)
    with check (true);
