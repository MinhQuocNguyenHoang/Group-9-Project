/***************************************************************************//**
 * @file
* @brief Silicon Labs Bluetooth Mesh Provisioner application (derived from
* embedded_provisioner example), built from BTMESH_SOC_EMPTY example.
 *******************************************************************************
 * # License
 * <b>Copyright 2024 Silicon Laboratories Inc. www.silabs.com</b>
 *******************************************************************************
 *
 * SPDX-License-Identifier: Zlib
 *
 * The licensor of this software is Silicon Laboratories Inc.
 *
 * This software is provided 'as-is', without any express or implied
 * warranty. In no event will the authors be held liable for any damages
 * arising from the use of this software.
 *
 * Permission is granted to anyone to use this software for any purpose,
 * including commercial applications, and to alter it and redistribute it
 * freely, subject to the following restrictions:
 *
 * 1. The origin of this software must not be misrepresented; you must not
 *    claim that you wrote the original software. If you use this software
 *    in a product, an acknowledgment in the product documentation would be
 *    appreciated but is not required.
 * 2. Altered source versions must be plainly marked as such, and must not be
 *    misrepresented as being the original software.
 * 3. This notice may not be removed or altered from any source distribution.
 *
 *******************************************************************************
 * # Experimental Quality
 * This code has not been formally tested and is provided as-is. It is not
 * suitable for production environments. In addition, this code will not be
 * maintained and there may be no bug maintenance planned for these resources.
 * Silicon Labs may update projects from time to time.
 ******************************************************************************/

/* System header */
#include <stdio.h>
#include <string.h>

#include "sl_btmesh.h"
#include "sl_bluetooth.h"
#include "gatt_db.h"

#include "app.h"
#include "app_log.h"
#include "app_assert.h"
#include "sl_btmesh_factory_reset.h"

#include "config.h"

/* Buttons headers */
#include "app_button_press.h"
#include "sl_simple_button.h"
#include "sl_simple_button_instances.h"

#ifdef SL_CATALOG_BTMESH_WSTK_LCD_PRESENT
#include "sl_btmesh_wstk_lcd.h"
#endif // SL_CATALOG_BTMESH_WSTK_LCD_PRESENT

/***************************************************************************//**
 * @addtogroup Application
 * @{
 ******************************************************************************/

#define EX_B0_PRESS                                 ((1) << 5)
#define EX_B1_PRESS                                 ((1) << 6)

#define VENDOR_ID             0x1221
#define MY_VENDOR_SERVER_ID   0x1111
#define MY_VENDOR_CLIENT_ID   0x2222
#define MY_VENDOR_RELAY_ID    0x3333

#define CUSTOM_STATUS_GRP_ADDR                      0xC001  // Server PUB -> Client SUB
#define CUSTOM_CTRL_GRP_ADDR                        0xC002  // Client PUB -> Server SUB
#define MESH_DEFAULT_PUB_TTL                        5       // TTL >= 2 required for Relay Node multi-hop!
#define BLE_MESH_UUID_LEN_BYTE (16)
#define BLE_ADDR_LEN_BYTE (6)

#define MAX_NUM_BTMESH_DEV (8)

device_table_entry_t bluetooth_device_table[MAX_NUM_BTMESH_DEV];

static const uint8_t fixed_netkey[16] = {0x23, 0x20, 0x70, 0x01, 0x23, 0x20, 0x70, 0x02, 0x23, 0x20, 0x71, 0x09, 0x23, 0x20, 0x71, 0x32};
static const uint8_t fixed_appkey[16] = {0x32, 0x71, 0x20, 0x23, 0x09, 0x71, 0x20, 0x23, 0x02, 0x70, 0x20, 0x23, 0x01, 0x70, 0x20, 0x23};

static uint8_t network_id = 0x0;
static uint16_t appkey_index = 0x0;
static uint16_t provisionee_addr;
static uuid_128 provisionee_uuid;
static uint16_t sub_address;

/// Length of the display name buffer
#define NAME_BUF_LEN                   20

/// Increase step of physical values (lightness, color temperature)
//#define INCREASE                       10
/// Decrease step of physical values (lightness, color temperature)
//#define DECREASE                       (-10)

/// Advertising Provisioning Bearer
#define PB_ADV                                      0x1
/// GATT Provisioning Bearer
#define PB_GATT                                     0x2

/// Used button index
#define BUTTON_PRESS_BUTTON_0          0
/// Used button index
#define BUTTON_PRESS_BUTTON_1          1

#ifdef SL_CATALOG_BTMESH_WSTK_LCD_PRESENT
#define lcd_print(...) sl_btmesh_LCD_write(__VA_ARGS__)
#else
#define lcd_print(...)
#endif // SL_CATALOG_BTMESH_WSTK_LCD_PRESENT

/* DCD parsing */

typedef struct {
  // model bindings to be done. for simplicity, all models are bound to same appkey in this example
  // (assuming there is exactly one appkey used and the same appkey is used for all model bindings)
  tsModel bind_model[4];
  uint8_t num_bind;
  uint8_t num_bind_done;

  // publish addresses for up to 4 models
  tsModel pub_model[4];
  uint16_t pub_address[4];
  uint8_t num_pub;
  uint8_t num_pub_done;

  // subscription addresses for up to 4 models
  tsModel sub_model[4];
  uint16_t sub_address[4];
  uint8_t num_sub;
  uint8_t num_sub_done;

} tsConfig;

// config data to be sent to last provisioned node:
tsConfig _sConfig;

// For selective provisioning
bool select_provisionee_mode = false;
int8_t select_provisionee_target = -1;
uint8_t max_provisionee_index = 0;
uint8_t unprov_dev = 0;

static int8_t is_bluetooth_device_present(const uint8_t * const addr);
static void config_check(void);

/*******************************************************************************
 * Application Init.
 ******************************************************************************/
SL_WEAK void app_init(void)
{
  /////////////////////////////////////////////////////////////////////////////
  // Put your additional application init code here!                         //
  // This is called once during start-up.                                    //
  /////////////////////////////////////////////////////////////////////////////
  app_log("Boot\r\n");

  // Enable buttons
  sl_simple_button_enable(&sl_button_btn0);
#ifndef SINGLE_BUTTON
  sl_simple_button_enable(&sl_button_btn1);
#endif // SINGLE_BUTTON
  // Wait
  sl_sleeptimer_delay_millisecond(1);
  // Enable button presses
  app_button_press_enable();
}

/*******************************************************************************
 * Application Process Action.
 ******************************************************************************/
SL_WEAK void app_process_action(void)
{
  /////////////////////////////////////////////////////////////////////////////
  // Put your additional application code here!                              //
  // This is called infinitely.                                              //
  // Do not call blocking functions from here!                               //
  /////////////////////////////////////////////////////////////////////////////
}

/*
 * Add one publication setting to the list of configurations to be done
 * */
static void config_pub_add(uint16_t model_id, uint16_t vendor_id, uint16_t address)
{
  _sConfig.pub_model[_sConfig.num_pub].model_id = model_id;
  _sConfig.pub_model[_sConfig.num_pub].vendor_id = vendor_id;
  _sConfig.pub_address[_sConfig.num_pub] = address;
  _sConfig.num_pub++;
}

/*
 * Add one subscription setting to the list of configurations to be done
 * */
static void config_sub_add(uint16_t model_id, uint16_t vendor_id, uint16_t address)
{
  _sConfig.sub_model[_sConfig.num_sub].model_id = model_id;
  _sConfig.sub_model[_sConfig.num_sub].vendor_id = vendor_id;
  _sConfig.sub_address[_sConfig.num_sub] = address;
  _sConfig.num_sub++;
}

/*
 * Add one appkey/model bind setting to the list of configurations to be done
 * */
static void config_bind_add(uint16_t model_id, uint16_t vendor_id)
{
  _sConfig.bind_model[_sConfig.num_bind].model_id = model_id;
  _sConfig.bind_model[_sConfig.num_bind].vendor_id = vendor_id;
  _sConfig.num_bind++;
}

#define MAX_RETRY 5
static uint8_t retry_count = 0;

static bool can_retry(uint16_t result)
{
  if (retry_count >= MAX_RETRY) {
    app_log("Failed (0x%x), give up. Please provision again.\r\n", result);
    return false;
  }
  retry_count++;
  app_log("Failed (0x%x), retry %d/%d\r\n", result, retry_count, MAX_RETRY);
  return true;
}

static void retry_get_dcd(void)
{
  uint32_t handle;
  _dcd_raw_len = 0;
  memset(_dcd_raw, 0, sizeof(_dcd_raw));
  sl_btmesh_config_client_get_dcd(network_id, provisionee_addr, 0, &handle);
}

static void retry_add_appkey(void)
{
  uint32_t handle;
  sl_btmesh_config_client_add_appkey(network_id, provisionee_addr,
                                     appkey_index, network_id, &handle);
}

static void retry_bind(void)
{
  uint32_t handle;
  uint8_t i = _sConfig.num_bind_done;
  sl_btmesh_config_client_bind_model(network_id, provisionee_addr, 0,
                                     _sConfig.bind_model[i].vendor_id,
                                     _sConfig.bind_model[i].model_id,
                                     appkey_index, &handle);
}

static void retry_pub(void)
{
  uint32_t handle;
  uint8_t i = _sConfig.num_pub_done;
  sl_btmesh_config_client_set_model_pub(network_id, provisionee_addr, 0,
                                        _sConfig.pub_model[i].vendor_id,
                                        _sConfig.pub_model[i].model_id,
                                        _sConfig.pub_address[i],
                                        appkey_index, 0, MESH_DEFAULT_PUB_TTL, 0, 0, 50, &handle);
}

static void retry_sub(void)
{
  uint32_t handle;
  uint8_t i = _sConfig.num_sub_done;
  sl_btmesh_config_client_add_model_sub(network_id, provisionee_addr, 0,
                                        _sConfig.sub_model[i].vendor_id,
                                        _sConfig.sub_model[i].model_id,
                                        _sConfig.sub_address[i], &handle);
}

/* Initialize the stack */
void init_bluetooth_device_table()
{
  /* Reset working structure */
  memset(&bluetooth_device_table, 0x00, (sizeof(device_table_entry_t) * MAX_NUM_BTMESH_DEV));

  return;
}

/***************************************************************************//**
 * Set device name in the GATT database. A unique name is generated using
 * the two last bytes from the Bluetooth address of this device. Name is also
 * displayed on the LCD.
 *
 * @param[in] addr  Pointer to Bluetooth address.
 ******************************************************************************/
static void set_device_name(bd_addr *addr)
{
  char name[NAME_BUF_LEN];
  sl_status_t result;

  // Create unique device name using the last two bytes of the Bluetooth address
  snprintf(name, NAME_BUF_LEN, "Provisioner %02x:%02x",
           addr->addr[1], addr->addr[0]);

  app_log("Device name: '%s'\r\n", name);

  result = sl_bt_gatt_server_write_attribute_value(gattdb_device_name,
                                                   0,
                                                   strlen(name),
                                                   (uint8_t *)name);
  if(result) {
    app_log("sl_bt_gatt_server_write_attribute_value() failed, code %lx\r\n", result);
  }

  // Show device name on the LCD
  lcd_print(name, SL_BTMESH_WSTK_LCD_ROW_NAME_CFG_VAL);
}

/***************************************************************************//**
 * Handles button press and does a factory reset
 *
 * @return true if there is no button press
 ******************************************************************************/
bool handle_reset_conditions(void)
{
  // If PB0 is held down then do full factory reset
  if(sl_simple_button_get_state(&sl_button_btn0) == SL_SIMPLE_BUTTON_PRESSED) {
    // Full factory reset
    sl_btmesh_initiate_full_reset();
    return false;
  }

#ifndef SINGLE_BUTTON
  // If PB1 is held down then do node factory reset
  if(sl_simple_button_get_state(&sl_button_btn1) == SL_SIMPLE_BUTTON_PRESSED) {
    // Node factory reset
    sl_btmesh_initiate_node_reset();
    return false;
  }
#endif // SL_CATALOG_BTN1_PRESENT
  return true;
}

/***************************************************************************//**
 * Handling of boot event.
 * If needed it performs factory reset. In other case it sets device name
 * and initialize mesh node.
 ******************************************************************************/
static void handle_boot_event(void)
{
  sl_status_t sc;
  bd_addr address;
  uint8_t address_type;
  // Check reset conditions and continue ifnot reset.
  if (handle_reset_conditions()) {
    sc = sl_bt_system_get_identity_address(&address, &address_type);
    app_assert_status_f(sc, "Failed to get Bluetooth address\r\n");
    set_device_name(&address);
    init_bluetooth_device_table();
  }
}

/***************************************************************************//**
 * Handling of stack events. Both Bluetooth LE and Bluetooth mesh events
 * are handled here.
 * @param[in] evt_id  Incoming event ID.
 * @param[in] evt     Pointer to incoming event.
 ******************************************************************************/
void sl_bt_on_event(sl_bt_msg_t *evt)
{
  sl_status_t sc;
  switch (SL_BT_MSG_ID(evt->header)) {
    case sl_bt_evt_system_boot_id:
      handle_boot_event();
      break;
    case sl_bt_evt_connection_opened_id:
      app_log("Connection opened\r\n");
      break;
    case sl_bt_evt_connection_closed_id:
      app_log("Connection closed\r\n");
      break;

      // -------------------------------
      // Handle Button Presses
    case sl_bt_evt_system_external_signal_id: {
      if(evt->data.evt_system_external_signal.extsignals & EX_B0_PRESS) {
        sc = sl_btmesh_prov_scan_unprov_beacons();
        if (sc != SL_STATUS_OK) {
            app_log("Scan unprovisioned beacons fail: 0x%.2lx\r\n", sc);
        } else {
            app_log("PB0 Pressed, scanning for unprovisioned beacons...\r\n");
            app_log("\r\nLong press BTN0 to provision the first seen Node. Long press BTN1 to list the unprovisioned nodes for targeted provisioning.\r\n\r\n");
        }
      }
    }
    break;
    default:
      break;
  }
}

void sl_btmesh_on_event(sl_btmesh_msg_t *evt)
{
  sl_btmesh_evt_config_client_dcd_data_t *pDCD;
  uint16_t result = 0;
  uint8_t idx; /* j short array index */
  int8_t dev_idx; /* device */
  uint16_t vendor_id;
  uint16_t model_id;
  uint16_t pub_address;
  sl_status_t sc;
  uint32_t handle;

  switch (SL_BT_MSG_ID(evt->header)) {
    case sl_btmesh_evt_node_reset_id:
      sl_btmesh_initiate_full_reset();
      break;
    case sl_btmesh_evt_prov_initialized_id: {
      // Check if a network already exists
      if (evt->data.evt_prov_initialized.networks == 0) {
        // No network present, create a new one
        sc = sl_btmesh_prov_create_network(network_id, 16, fixed_netkey);
        if(sc != SL_STATUS_OK) {
          app_log("sl_btmesh_prov_create_network: failed 0x%.2lx\r\n", sc);
        } else {
          app_log("Success, netkey id = %x\r\n", network_id);
        }

        size_t max_application_key_size = 16;
        size_t application_key_len = 16;
        uint8_t application_key[16];
        sc = sl_btmesh_prov_create_appkey(network_id,
                                          appkey_index,
                                          16,
                                          fixed_appkey,
                                          max_application_key_size,
                                          &application_key_len,
                                          application_key);
        if(sc != SL_STATUS_OK) {
          app_log("sl_btmesh_prov_create_appkey: failed 0x%.2lx\r\n", sc);
        } else {
          app_log("Success, appkey id = %x\r\n", appkey_index);
        }
      } else {
        // Network already exists, use the existing network id
        app_log("Network already exists, using existing network id = %x\r\n", network_id);
        app_log("Appkey already exists, using existing appkey index = %x\r\n", appkey_index);
      }

      /* Networks  */
      app_log("Networks: 0x%x\r\n", evt->data.evt_prov_initialized.networks);

      /* Address */
      app_log("Address: 0x%x\r\n", evt->data.evt_prov_initialized.address);

      /* Ivi  */
      app_log("Ivi: 0x%lx", evt->data.evt_prov_initialized.iv_index);
      app_log("\r\n");

      app_log("Press PB0 to see the list of beacons.\r\n");
      lcd_print("PB0: Scan Beacons", 3);
      lcd_print("Hold PB0: Prov", 4);
      lcd_print("Hold PB1: List", 5);

      // Phat moi goi 3 lan va cho phan hoi cau hinh lau hon (10 s)
      sl_btmesh_test_set_nettx(2, 2);
      sl_btmesh_config_client_set_default_timeout(10000, 120000);

//      sl_btmesh_generic_client_init();
    }
    break;
    case sl_btmesh_evt_prov_initialization_failed_id:
      app_log("Failed: 0x%x\r\n", evt->data.evt_prov_initialization_failed.result);
    break;
    case sl_btmesh_evt_prov_unprov_beacon_id:
      /* PB-ADV only */
      if(0 == evt->data.evt_prov_unprov_beacon.bearer) {
        /* Get BT mesh device index */
        dev_idx = is_bluetooth_device_present(&evt->data.evt_prov_unprov_beacon.address.addr[0]);

        /* fill up btmesh device struct */
        if(0 > dev_idx) {
          /* Device is not present */
          for(idx = 0; idx < MAX_NUM_BTMESH_DEV; idx++) {
            if(0x00 == bluetooth_device_table[idx].address.addr[0] &&
               0x00 == bluetooth_device_table[idx].address.addr[1] &&
               0x00 == bluetooth_device_table[idx].address.addr[2] &&
               0x00 == bluetooth_device_table[idx].address.addr[3] &&
               0x00 == bluetooth_device_table[idx].address.addr[4] &&
               0x00 == bluetooth_device_table[idx].address.addr[5]
            ){
              memcpy(&bluetooth_device_table[idx].address.addr[0], &evt->data.evt_prov_unprov_beacon.address.addr[0], BLE_ADDR_LEN_BYTE);
              memcpy(&bluetooth_device_table[idx].uuid.data[0], &evt->data.evt_prov_unprov_beacon.uuid.data[0], BLE_MESH_UUID_LEN_BYTE);
              unprov_dev ++;

              /* Display info banner */
              app_log("\r\nURI hash: 0x%lx\r\n", evt->data.evt_prov_unprov_beacon.uri_hash);
              app_log("Bearer: 0x%x\r\n", evt->data.evt_prov_unprov_beacon.bearer);
              app_log("Address: 0x%x:0x%x:0x%x:0x%x:0x%x:0x%x\r\n", bluetooth_device_table[idx].address.addr[0],
                                                                 bluetooth_device_table[idx].address.addr[1],
                                                                 bluetooth_device_table[idx].address.addr[2],
                                                                 bluetooth_device_table[idx].address.addr[3],
                                                                 bluetooth_device_table[idx].address.addr[4],
                                                                 bluetooth_device_table[idx].address.addr[5]);
              app_log("Net id: %d\r\n", network_id);
              app_log("UUID: ");
              for(uint8_t i = BLE_MESH_UUID_LEN_BYTE; i > 0; i--) app_log("0x%.2x:", bluetooth_device_table[idx].uuid.data[i - 1]);
              app_log("\r\n");
              app_log("Address type: 0x%x", evt->data.evt_prov_unprov_beacon.address_type);
              app_log("\r\n");
              break;
            }
          }
        }
      }

      break;
    /* Provisioning */
    case sl_btmesh_evt_prov_provisioning_failed_id:
      app_log("Provisioning failed\r\n");
      break;
    case sl_btmesh_evt_prov_device_provisioned_id:
      provisionee_addr = evt->data.evt_prov_device_provisioned.address;
      provisionee_uuid = evt->data.evt_prov_device_provisioned.uuid;
      app_log("Node successfully provisioned.\r\n"
              "Address: %4.4x\r\n", provisionee_addr);

      app_log("UUID: ");
      for(uint8_t i = BLE_MESH_UUID_LEN_BYTE; i > 0; i--) app_log("0x%.2x:", provisionee_uuid.data[i - 1]);
      app_log("\r\n");

      app_log("Getting dcd ...\r\n");

      retry_count = 0;
      _dcd_raw_len = 0;
      memset(_dcd_raw, 0, sizeof(_dcd_raw));

      sc = sl_btmesh_config_client_get_dcd(network_id,
                                           provisionee_addr,
                                           0,
                                           &handle);
      if(sc == 0x0181) {
        app_log(".");
      } else if(sc != SL_STATUS_OK) {
        app_log("sl_btmesh_config_client_get_dcd failed with result 0x%lX (%ld) addr %x\r\n", sc, sc, provisionee_addr);
      }
      else {
        app_log("Requesting DCD from the node...\r\n");
      }

      break;

    /* Config events */
    case sl_btmesh_evt_config_client_dcd_data_id:
      pDCD = &evt->data.evt_config_client_dcd_data;
      app_log("DCD data event, received %u bytes\r\n", pDCD->data.len);

      // copy the data into one large array. the data may come in multiple smaller pieces.
      // the data is not decoded until all DCD events have been received (see below)
      if((_dcd_raw_len + pDCD->data.len) <= 256) {
        memcpy(&(_dcd_raw[_dcd_raw_len]), pDCD->data.data, pDCD->data.len);
        _dcd_raw_len += pDCD->data.len;
      }

      break;
    case sl_bt_evt_connection_opened_id:
      app_log("LE connection opened\r\n");
      break;

    case sl_btmesh_evt_config_client_dcd_data_end_id:
      if (evt->data.evt_config_client_dcd_data_end.result != SL_STATUS_OK) {
        if (can_retry(evt->data.evt_config_client_dcd_data_end.result)) {
          retry_get_dcd();
        }
        break;
      }
      retry_count = 0;
      app_log("DCD data end event. Decoding the data.\r\n");
      // decode the DCD content
      DCD_decode();

      // check the desired configuration settings depending on what's in the DCD
      config_check();

      sc = sl_btmesh_config_client_add_appkey(network_id,
                                              provisionee_addr,
                                              appkey_index,
                                              network_id,
                                              &handle);
      if(sc == SL_STATUS_OK) {
        app_log("Deploying appkey to node 0x%4.4x\r\n", provisionee_addr);
      } else {
        app_log("Appkey deployment failed. addr %x, error: %lx\r\n", provisionee_addr, sc);
      }

      lcd_print("DCD received", SL_BTMESH_WSTK_LCD_ROW_STATUS_CFG_VAL);

      break;
    case sl_btmesh_evt_config_client_appkey_status_id:
      result = evt->data.evt_config_client_appkey_status.result;
      if(result == SL_STATUS_OK) {
        app_log("Appkey added\r\n");
        retry_count = 0;
        /* move to next step which is binding appkey to models */

        // take the next model from the list of models to be bound with application key.
        // for simplicity, the same appkey is used for all models but it is possible to also use several appkeys
        model_id = _sConfig.bind_model[_sConfig.num_bind_done].model_id;
        vendor_id = _sConfig.bind_model[_sConfig.num_bind_done].vendor_id;
        app_log("APP BIND, config %d/%d: model %4.4x key index %x\r\n", _sConfig.num_bind_done+1, _sConfig.num_bind, model_id, appkey_index);

        sc = sl_btmesh_config_client_bind_model(network_id,
                                                provisionee_addr,
                                                0,
                                                vendor_id,
                                                model_id,
                                                appkey_index,
                                                &handle);
        if(sc == SL_STATUS_OK) {
          app_log("Binding model 0x%4.4x\r\n", model_id);
        } else {
          app_log("Binding model %x, error: %lx\r\n", model_id, sc);
        }
      } else if (can_retry(result)) {
        retry_add_appkey();
      }
      break;
    case sl_btmesh_evt_config_client_binding_status_id:
      result = evt->data.evt_config_client_binding_status.result;
      if(result == SL_STATUS_OK) {
        app_log("Bind complete\r\n");
        retry_count = 0;
        _sConfig.num_bind_done++;

        if(_sConfig.num_bind_done < _sConfig.num_bind) {
          // take the next model from the list of models to be bound with application key.
          // for simplicity, the same appkey is used for all models but it is possible to also use several appkeys
          model_id = _sConfig.bind_model[_sConfig.num_bind_done].model_id;
          vendor_id = _sConfig.bind_model[_sConfig.num_bind_done].vendor_id;
          if (vendor_id == MY_VENDOR_SERVER_ID || vendor_id == MY_VENDOR_CLIENT_ID) {

          }

          app_log("APP BIND, config %d/%d: model %4.4x key index %x\r\n", _sConfig.num_bind_done+1, _sConfig.num_bind, model_id, appkey_index);

          sc = sl_btmesh_config_client_bind_model(network_id,
                                                  provisionee_addr,
                                                  0,
                                                  vendor_id,
                                                  model_id,
                                                  appkey_index,
                                                  &handle);
          if(sc == SL_STATUS_OK) {
            app_log("Binding model 0x%4.4x\r\n", model_id);
          } else {
            app_log("Binding model %x, error: %lx\r\n", model_id, sc);
          }
        } else {
          app_log("All models are binded, setting publication\r\n");
          lcd_print("Model binded", SL_BTMESH_WSTK_LCD_ROW_STATUS_CFG_VAL);
          // get the next model/address pair from the configuration list:
          model_id = _sConfig.pub_model[_sConfig.num_pub_done].model_id;
          vendor_id = _sConfig.pub_model[_sConfig.num_pub_done].vendor_id;
          pub_address = _sConfig.pub_address[_sConfig.num_pub_done];

          app_log("PUB SET, config %d/%d: model %4.4x -> address %4.4x\r\n", _sConfig.num_pub_done+1, _sConfig.num_pub, model_id, pub_address);

          sc = sl_btmesh_config_client_set_model_pub(network_id,
                                                     provisionee_addr,
                                                     0, /* element index */
                                                     vendor_id,
                                                     model_id,
                                                     pub_address,
                                                     appkey_index,
                                                     0, /* friendship credential flag */
                                                     MESH_DEFAULT_PUB_TTL, /* TTL=5 enables multi-hop Relay */
                                                     0, /* period = NONE */
                                                     0, /* Publication retransmission count */
                                                     50,  /* Publication retransmission interval */
                                                     &handle);
          if(sc == SL_STATUS_OK) {
            app_log("Waiting pub ack\r\n");
          }
        }
      } else if (can_retry(result)) {
        retry_bind();
      }
      break;
    case sl_btmesh_evt_config_client_model_pub_status_id:
      result = evt->data.evt_config_client_model_pub_status.result;
      if(result == SL_STATUS_OK) {
        app_log("Pub set OK\r\n");
        retry_count = 0;
        _sConfig.num_pub_done++;

        if(_sConfig.num_pub_done < _sConfig.num_pub) {
          /* more publication settings to be done
          ** get the next model/address pair from the configuration list: */
          model_id = _sConfig.pub_model[_sConfig.num_pub_done].model_id;
          vendor_id = _sConfig.pub_model[_sConfig.num_pub_done].vendor_id;
          pub_address = _sConfig.pub_address[_sConfig.num_pub_done];

          app_log("PUB SET, config %d/%d: model %4.4x -> address %4.4x\r\n", _sConfig.num_pub_done+1, _sConfig.num_pub, model_id, pub_address);

          sc = sl_btmesh_config_client_set_model_pub(network_id,
                                                     provisionee_addr,
                                                     0, /* element index */
                                                     vendor_id,
                                                     model_id,
                                                     pub_address,
                                                     appkey_index,
                                                     0, /* friendship credential flag */
                                                     MESH_DEFAULT_PUB_TTL, /* TTL=5 enables multi-hop Relay */
                                                     0, /* period = NONE */
                                                     0, /* Publication retransmission count */
                                                     50,  /* Publication retransmission interval */
                                                     &handle);
        } else {
          // move to next step which is configuring subscription settings
          // get the next model/address pair from the configuration list:
          model_id = _sConfig.sub_model[_sConfig.num_sub_done].model_id;
          vendor_id = _sConfig.sub_model[_sConfig.num_sub_done].vendor_id;
          sub_address = _sConfig.sub_address[_sConfig.num_sub_done];
          app_log("Publication setting are done, setting subscription\r\n");
          lcd_print("PUB set", SL_BTMESH_WSTK_LCD_ROW_STATUS_CFG_VAL);

          app_log("SUB ADD, config %d/%d: model %4.4x -> address %4.4x\r\n", _sConfig.num_sub_done+1, _sConfig.num_sub, model_id, sub_address);

          sc = sl_btmesh_config_client_add_model_sub(network_id,
                                                     provisionee_addr,
                                                     0,
                                                     vendor_id,
                                                     model_id,
                                                     sub_address,
                                                     &handle);
          if(sc == SL_STATUS_OK) {
            app_log("Waiting sub ack\r\n");
          }
        }
      } else if (can_retry(result)) {
        retry_pub();
      }
      break;
    case sl_btmesh_evt_config_client_model_sub_status_id:
      result = evt->data.evt_config_client_model_sub_status.result;
      if(result == SL_STATUS_OK) {
        app_log("Sub add OK\r\n");
        retry_count = 0;
        _sConfig.num_sub_done++;
        if(_sConfig.num_sub_done < _sConfig.num_sub) {
          // move to next step which is configuring subscription settings
          // get the next model/address pair from the configuration list:
          model_id = _sConfig.sub_model[_sConfig.num_sub_done].model_id;
          vendor_id = _sConfig.sub_model[_sConfig.num_sub_done].vendor_id;
          sub_address = _sConfig.sub_address[_sConfig.num_sub_done];

          app_log("SUB ADD, Config %d/%d: model %4.4x -> address %4.4x\r\n", _sConfig.num_sub_done+1, _sConfig.num_sub, model_id, sub_address);

          sc = sl_btmesh_config_client_add_model_sub(network_id,
                                                     provisionee_addr,
                                                     0,
                                                     vendor_id,
                                                     model_id,
                                                     sub_address,
                                                     &handle);
          if(sc == SL_STATUS_OK) {
            app_log("Waiting sub ack\r\n");
          }
        } else {
          app_log("***\r\nConfiguration complete for node 0x%04X (TTL=%d, Relay ready)\r\n***\r\n",
                  provisionee_addr, MESH_DEFAULT_PUB_TTL);
          app_log("\r\nLong press BTN0 to provision the first seen Node. Long press BTN1 to list the unprovisioned nodes for targeted provisioning.\r\n\r\n");
          char prov_buf[24];
          snprintf(prov_buf, sizeof(prov_buf), "Prov OK: 0x%04X", provisionee_addr);
          lcd_print(prov_buf, SL_BTMESH_WSTK_LCD_ROW_STATUS_CFG_VAL);
        }
      } else if (can_retry(result)) {
        retry_sub();
      }
      break;
    case sl_btmesh_evt_generic_server_client_request_id:
      app_log("Server_address %x elem_index %x model_id %x client_address %x appkey_index %x\r\n",
              evt->data.evt_generic_server_client_request.server_address,
              evt->data.evt_generic_server_client_request.elem_index,
              evt->data.evt_generic_server_client_request.model_id,
              evt->data.evt_generic_server_client_request.client_address,
              evt->data.evt_generic_server_client_request.appkey_index);
      break;
    case sl_btmesh_evt_node_model_config_changed_id:
      app_log("Node_config_state %x element_address %x vendor_id %x model_id %x\r\n",
              evt->data.evt_node_model_config_changed.node_config_state,
              evt->data.evt_node_model_config_changed.element_address,
              evt->data.evt_node_model_config_changed.vendor_id,
              evt->data.evt_node_model_config_changed.model_id);
      break;
    case sl_btmesh_evt_prov_start_sent_id:
      app_log("Provisioning node: %02x\r\n", evt->data.evt_prov_start_sent.uuid.data[0]);
      break;
    case sl_btmesh_evt_prov_capabilities_id:
      app_log("UUID of device to be provisioned: %02x\r\n", evt->data.evt_prov_capabilities.uuid.data[0]);
      break;

    default:
      app_log("Unhandled evt: %8.8x class %2.2x method %2.2x\r\n", (unsigned int)SL_BT_MSG_ID(evt->header),
                                                                   (unsigned int)((SL_BT_MSG_ID(evt->header) >> 16) & 0xFF),
                                                                   (unsigned int)((SL_BT_MSG_ID(evt->header) >> 24) & 0xFF));
      break;
  }

  return;
}

void provision_bluetooth_device(device_table_entry_t *device)
{
  sl_status_t sc;
  /* provisioning using ADV bearer (this is the default) */
  sl_btmesh_prov_create_provisioning_session(network_id, device->uuid, 0);
  sc = sl_btmesh_prov_provision_adv_device(device->uuid);
  if(sc == SL_STATUS_OK) {
    app_log("Provisioning success:\r\n");
    device->is_provisioned = 0x01;
    unprov_dev --;
  } else {
    app_log("Provisioning fail %lX:\r\n", sc);
  }

  app_log("Net id: %d\r\n", network_id);
  app_log("UUID: ");
  for(uint8_t i = BLE_MESH_UUID_LEN_BYTE; i > 0; i--) app_log("0x%.2x:", device->uuid.data[i - 1]);
  app_log("\r\n");

  return;
}

void select_bluetooth_device(eMesh_Prov_Node_t eStrategy)
{
  if(eMESH_PROV_ALL == eStrategy ||
     eMESH_PROV_NEXT == eStrategy) {
    for(uint8_t dev_idx = 0; dev_idx < MAX_NUM_BTMESH_DEV; dev_idx++) {

      /* check if non null and unprovisioned */
      if((0x00 != bluetooth_device_table[dev_idx].address.addr[0] ||
          0x00 != bluetooth_device_table[dev_idx].address.addr[1] ||
          0x00 != bluetooth_device_table[dev_idx].address.addr[2] ||
          0x00 != bluetooth_device_table[dev_idx].address.addr[3] ||
          0x00 != bluetooth_device_table[dev_idx].address.addr[4] ||
          0x00 != bluetooth_device_table[dev_idx].address.addr[5]) &&
          0x00 == bluetooth_device_table[dev_idx].is_provisioned
      ){
        provision_bluetooth_device(&bluetooth_device_table[dev_idx]);
        break;
      }
    }
  }

  return;
}

void print_bluetooth_device_table()
{
  select_provisionee_mode = true;

  for(uint8_t dev_idx = 0; dev_idx < MAX_NUM_BTMESH_DEV; dev_idx++) {

    /* check if non null and unprovisioned */
    if((0x00 != bluetooth_device_table[dev_idx].address.addr[0] ||
        0x00 != bluetooth_device_table[dev_idx].address.addr[1] ||
        0x00 != bluetooth_device_table[dev_idx].address.addr[2] ||
        0x00 != bluetooth_device_table[dev_idx].address.addr[3] ||
        0x00 != bluetooth_device_table[dev_idx].address.addr[4] ||
        0x00 != bluetooth_device_table[dev_idx].address.addr[5]) &&
        0x00 == bluetooth_device_table[dev_idx].is_provisioned
    ){
      app_log("Index: %d - ", dev_idx);
      app_log("Address: 0x%x:0x%x:0x%x:0x%x:0x%x:0x%x\r\n", bluetooth_device_table[dev_idx].address.addr[0],
                                                         bluetooth_device_table[dev_idx].address.addr[1],
                                                         bluetooth_device_table[dev_idx].address.addr[2],
                                                         bluetooth_device_table[dev_idx].address.addr[3],
                                                         bluetooth_device_table[dev_idx].address.addr[4],
                                                         bluetooth_device_table[dev_idx].address.addr[5]);
      max_provisionee_index = dev_idx;
    }
  }

  app_log("\n\rSelect device [Index] with BTN0/1 - Press BTN0 for more than 1s to provision it:\r\nIndex:  ");
  return;
}

static int8_t is_bluetooth_device_present(const uint8_t * restrict const addr)
{
  uint8_t *pdata;
  int8_t res_val;

  /* Initialize locals */
  res_val=-1; /* Pessimistic assumption, dev isn't present */
  pdata=NULL;

  for(uint8_t idx=0; idx < MAX_NUM_BTMESH_DEV; idx++) {
      pdata=(uint8_t*)(&bluetooth_device_table[idx].address.addr[0]);

      if(addr[0] == pdata[0] &&
         addr[1] == pdata[1] &&
         addr[2] == pdata[2] &&
         addr[3] == pdata[3] &&
         addr[4] == pdata[4] &&
         addr[5] == pdata[5]
      ){
        res_val=idx;
        break;
      }
  }

  return res_val;
}

static void config_check()
{
  memset(&_sConfig, 0, sizeof(_sConfig));
  // scan the SIG models in the DCD data
  for(int i = 0; i < _sDCD_Prim.numSIGModels; i++) {
      // Process for SIG Models
  }
  for(int i = 0; i < _sDCD_Prim.numVendorModels; i++) {
      // Process for SIG Models
    if(_sDCD_Prim.vendor_models[i].model_id == MY_VENDOR_SERVER_ID) {
        config_pub_add(MY_VENDOR_SERVER_ID, VENDOR_ID, CUSTOM_STATUS_GRP_ADDR);
        config_sub_add(MY_VENDOR_SERVER_ID, VENDOR_ID, CUSTOM_CTRL_GRP_ADDR);
        config_bind_add(MY_VENDOR_SERVER_ID, VENDOR_ID);
    }
    if(_sDCD_Prim.vendor_models[i].model_id == MY_VENDOR_CLIENT_ID) {
        config_pub_add(MY_VENDOR_CLIENT_ID, VENDOR_ID, CUSTOM_CTRL_GRP_ADDR);
        config_sub_add(MY_VENDOR_CLIENT_ID, VENDOR_ID, CUSTOM_STATUS_GRP_ADDR);
        config_bind_add(MY_VENDOR_CLIENT_ID, VENDOR_ID);
    }
    if(_sDCD_Prim.vendor_models[i].model_id == MY_VENDOR_RELAY_ID) {
        config_pub_add(MY_VENDOR_RELAY_ID, VENDOR_ID, CUSTOM_CTRL_GRP_ADDR);
        config_sub_add(MY_VENDOR_RELAY_ID, VENDOR_ID, CUSTOM_CTRL_GRP_ADDR);
        config_bind_add(MY_VENDOR_RELAY_ID, VENDOR_ID);
    }
  }
}

/***************************************************************************//**
 * Button press Callbacks
 ******************************************************************************/

void app_button_press_select_provisionee_cb(uint8_t button, uint8_t duration)
{
  // Selecting action by duration
  switch (duration) {
    case APP_BUTTON_PRESS_DURATION_SHORT:
      // Handling of button press less than 0.25s
      if(button == BUTTON_PRESS_BUTTON_0) {
        if(select_provisionee_target < max_provisionee_index) select_provisionee_target++;
        else select_provisionee_target = 0;
      } else {
        if(select_provisionee_target > 0) select_provisionee_target--;
        else select_provisionee_target = max_provisionee_index;
      }

      if(select_provisionee_target > max_provisionee_index || select_provisionee_target < 0) return;

      // Step back two positions and print the Index
      sl_iostream_t *stream = sl_iostream_get_default();
      sl_iostream_putchar(stream, 0x08);
      sl_iostream_putchar(stream, 0x08);
      app_log("%*d", 2, select_provisionee_target);
      break;
    case APP_BUTTON_PRESS_DURATION_LONG:
      if(button == BUTTON_PRESS_BUTTON_0) {
        app_log("\n\n");
        select_provisionee_mode = false;

        if(select_provisionee_target > max_provisionee_index || select_provisionee_target < 0) {
            app_log("Please, select a valid device [Index]!\r\n");
            select_provisionee_target = -1;
            return;
        }
        if(!bluetooth_device_table[select_provisionee_target].is_provisioned) provision_bluetooth_device(&bluetooth_device_table[select_provisionee_target]);
        else app_log("Device is already provisioned!\r\n");

        select_provisionee_target = -1;
      }
      break;
    default:
      break;
  }

  return;
}

void app_button_press_cb(uint8_t button, uint8_t duration)
{
  if(select_provisionee_mode) {
      app_button_press_select_provisionee_cb(button, duration);
      return;
  }

  // Selecting action by duration
  switch (duration) {
    case APP_BUTTON_PRESS_DURATION_SHORT:
      // Handling of button press less than 0.25s
      if (button == BUTTON_PRESS_BUTTON_0) {
        sl_bt_external_signal(EX_B0_PRESS);
      } else {
        sl_bt_external_signal(EX_B1_PRESS);
      }
      break;
    case APP_BUTTON_PRESS_DURATION_MEDIUM:
      // Handling of button press greater than 0.25s and less than 1s
      break;
    case APP_BUTTON_PRESS_DURATION_LONG:
      // Handling of button press greater than 1s and less than 5s
      if(button == BUTTON_PRESS_BUTTON_0) {
        select_bluetooth_device(eMESH_PROV_NEXT);
      } else {
        if (unprov_dev == 0) {
            app_log("No unprovisioned devices!\r\n");
        } else {
            print_bluetooth_device_table();
        }
      }
      break;
    case APP_BUTTON_PRESS_DURATION_VERYLONG:
      break;
    default:
      break;
  }
}
