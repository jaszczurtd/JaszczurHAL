/* An OTA exchange that departs from the protocol: the steps of jh ota upload
 * with another announcement, another proof or an early end. */
#include "jh_ota_client.h"
#include "jh_verify_ota.h"
#include <stdio.h>

JB_STATIC_ASSERT(JH_VERIFY_OTA_PROOF_SIZE == JH_OTA_PROOF_BUFFER_SIZE,
                 "room for the proof of the OTA client");

static hal_status_t prove(jh_ota_client_t *client,
                          const jh_verify_ota_exchange_t *exchange) {
  if (client->nonce[0] == '\0')
    return HAL_OK;
  hal_status_t status = jh_ota_client_form_proof(client);
  if (exchange->proof != NULL)
    (void)snprintf(client->proof, sizeof client->proof, "%s", exchange->proof);
  if (status == HAL_OK && exchange->foreign)
    status = jh_ota_client_open_control(client);
  return status == HAL_OK ? jh_ota_client_send_proof(client) : status;
}

static hal_status_t send_image(jh_ota_client_t *client,
                               const jh_verify_ota_exchange_t *exchange,
                               jh_verify_ota_outcome_t *outcome) {
  outcome->step = JH_VERIFY_OTA_TRANSFER;
  hal_status_t status =
      jh_ota_client_transfer(client, exchange->image, exchange->bytes);
  if (status == HAL_OK && exchange->bytes == exchange->length) {
    outcome->step = JH_VERIFY_OTA_CONFIRM;
    status = jh_ota_client_confirm(client);
  }
  return status;
}

static hal_status_t announce(jh_ota_client_t *client,
                             const jh_verify_ota_exchange_t *exchange) {
  jh_ota_invitation_t *invitation = &client->invitation;
  const hal_status_t status =
      jh_ota_client_announce(client, exchange->image, exchange->length);
  invitation->command = exchange->command;
  if (exchange->size != 0)
    invitation->image_size = exchange->size;
  if (exchange->md5 != NULL)
    (void)snprintf(invitation->image_md5, sizeof invitation->image_md5, "%s",
                   exchange->md5);
  return status;
}

hal_status_t jh_verify_ota_exchange(const jh_verify_ota_exchange_t *exchange,
                                    jh_verify_ota_outcome_t *outcome) {
  jh_ota_client_t client;
  *outcome = (jh_verify_ota_outcome_t){.step = JH_VERIFY_OTA_SETUP};
  hal_status_t status =
      jh_ota_client_init(&client, &exchange->options, &outcome->operation);
  if (status == HAL_OK)
    status = announce(&client, exchange);
  if (status == HAL_OK)
    status = jh_ota_client_open(&client);
  if (status == HAL_OK) {
    outcome->step = JH_VERIFY_OTA_INVITE;
    status = jh_ota_client_invite(&client);
  }
  if (status == HAL_OK) {
    outcome->step = JH_VERIFY_OTA_PROVE;
    status = prove(&client, exchange);
  }
  if (status == HAL_OK) {
    outcome->step = JH_VERIFY_OTA_CONNECT;
    status = jh_ota_client_accept(&client);
  }
  if (status == HAL_OK)
    status = send_image(&client, exchange, outcome);
  outcome->acknowledged = client.acknowledged;
  outcome->closed = client.closed;
  (void)snprintf(outcome->proof, sizeof outcome->proof, "%s", client.proof);
  jh_ota_client_close(&client);
  return status;
}
