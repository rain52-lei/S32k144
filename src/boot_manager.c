#include "boot_manager.h"
#include "bcm.h"
#include <string.h>
static uint32_t rd(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
static void wr(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}
uint32_t boot_slot_address(unsigned slot) {
    return slot == 0U ? BCM_SLOT_A : BCM_SLOT_B;
}
void boot_encode(const boot_manager_t *m, uint8_t p[128]) {
    unsigned i;
    memset(p, 0xFF, 128U);
    memcpy(p, "BCBT", 4U);
    wr(p + 4U, m->generation);
    p[8] = 1U;
    p[9] = m->active;
    p[10] = m->pending;
    p[11] = m->tried;
    for (i = 0; i < 2U; i++) {
        wr(p + 16U + i * 12U, m->image[i].length);
        wr(p + 20U + i * 12U, m->image[i].crc);
        wr(p + 24U + i * 12U, m->image[i].version);
    }
    wr(p + 112U, bcm_crc32(p, 112U));
    memcpy(p + 120U, "COMMITOK", 8U);
}
bool boot_decode(boot_manager_t *m, const uint8_t p[128]) {
    unsigned i;
    if (memcmp(p, "BCBT", 4U) || p[8] != 1U || p[9] > 1U || (p[10] > 1U && p[10] != 0xFFU) ||
        p[11] > 1U || memcmp(p + 120U, "COMMITOK", 8U) || rd(p + 112U) != bcm_crc32(p, 112U)) {
        return false;
    }
    m->generation = rd(p + 4U);
    m->active = p[9];
    m->pending = p[10];
    m->tried = p[11];
    for (i = 0; i < 2U; i++) {
        m->image[i].length = rd(p + 16U + i * 12U);
        m->image[i].crc = rd(p + 20U + i * 12U);
        m->image[i].version = rd(p + 24U + i * 12U);
        if (m->image[i].length > BCM_SLOT_SIZE) {
            return false;
        }
    }
    m->valid = true;
    return true;
}
bool boot_load(boot_manager_t *m, const boot_flash_t *flash) {
    uint8_t p[128];
    boot_manager_t other;
    bool first, second;
    memset(m, 0, sizeof(*m));
    memset(&other, 0, sizeof(other));
    m->flash = *flash;
    m->pending = 0xFFU;
    first = flash->read(flash->user, BCM_META_0, p, sizeof(p)) && boot_decode(m, p);
    second = flash->read(flash->user, BCM_META_1, p, sizeof(p)) && boot_decode(&other, p);
    if (second && (!first || (int32_t)(other.generation - m->generation) > 0)) {
        m->generation = other.generation;
        m->active = other.active;
        m->pending = other.pending;
        m->tried = other.tried;
        memcpy(m->image, other.image, sizeof(m->image));
        m->copy = 1U;
        m->valid = true;
    } else {
        m->valid = first;
        m->copy = 0U;
    }
    return m->valid;
}
bool boot_store(boot_manager_t *m) {
    uint8_t p[128], verify[128];
    uint8_t next = (uint8_t)(m->copy ^ 1U);
    uint32_t address = next ? BCM_META_1 : BCM_META_0;
    uint32_t old = m->generation;
    bool old_valid = m->valid;
    ++m->generation;
    boot_encode(m, p);
    if (!m->flash.erase(m->flash.user, address) ||
        !m->flash.program(m->flash.user, address, p, 120U) ||
        !m->flash.read(m->flash.user, address, verify, 120U) || memcmp(p, verify, 120U) ||
        !m->flash.program(m->flash.user, address + 120U, p + 120U, 8U) ||
        !m->flash.read(m->flash.user, address, verify, 128U) || memcmp(p, verify, 128U)) {
        m->generation = old;
        m->valid = old_valid;
        m->storage_fault = true;
        return false;
    }
    m->copy = next;
    m->valid = true;
    return true;
}
bool boot_image_valid(const boot_manager_t *m, unsigned slot) {
    uint8_t p[128];
    uint32_t position = 0U, crc = 0xFFFFFFFFU;
    unsigned k;
    uint32_t base, sp, pc, n;
    if (slot > 1U || m->image[slot].length < 1024U || m->image[slot].length > BCM_SLOT_SIZE) {
        return false;
    }
    base = boot_slot_address(slot);
    if (!m->flash.read(m->flash.user, base, p, 8U)) {
        return false;
    }
    sp = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    pc = (uint32_t)p[4] | ((uint32_t)p[5] << 8) | ((uint32_t)p[6] << 16) | ((uint32_t)p[7] << 24);
    if (sp < 0x1FFF8000U || sp > BCM_HANDOFF || (sp & 7U) || !(pc & 1U) || (pc & ~1U) < base ||
        (pc & ~1U) >= base + m->image[slot].length) {
        return false;
    }
    while (position < m->image[slot].length) {
        n = m->image[slot].length - position;
        if (n > sizeof(p)) {
            n = sizeof(p);
        }
        if (!m->flash.read(m->flash.user, base + position, p, n)) {
            return false;
        }
        for (k = 0; k < n; k++) {
            unsigned bit;
            crc ^= p[k];
            for (bit = 0; bit < 8U; bit++) {
                crc = (crc >> 1) ^ ((0U - (crc & 1U)) & 0xEDB88320U);
            }
        }
        position += n;
    }
    return (crc ^ 0xFFFFFFFFU) == m->image[slot].crc;
}
int boot_select(boot_manager_t *m) {
    unsigned p;
    if (!m->valid || m->storage_fault) {
        return -1;
    }
    if (m->pending < 2U) {
        p = m->pending;
        if (!m->tried && boot_image_valid(m, p)) {
            m->tried = 1U;
            if (!boot_store(m)) {
                return -1;
            }
            return (int)p;
        }
        m->pending = 0xFFU;
        m->tried = 0U;
        if (!boot_store(m)) {
            return -1;
        }
    }
    return boot_image_valid(m, m->active) ? (int)m->active : -1;
}
bool boot_confirm(boot_manager_t *m, unsigned slot, uint32_t generation) {
    if (!m->valid || slot > 1U || m->pending != slot || !m->tried || m->generation != generation ||
        !boot_image_valid(m, slot)) {
        return false;
    }
    m->active = (uint8_t)slot;
    m->pending = 0xFFU;
    m->tried = 0U;
    return boot_store(m);
}
bool boot_begin_erase(boot_manager_t *m) {
    if (m->storage_fault || m->erasing || m->downloading || m->pending < 2U) {
        return false;
    }
    m->download_slot = m->valid ? (uint8_t)(m->active ^ 1U) : 0U;
    m->erase_pos = 0U;
    m->erasing = true;
    m->erased = false;
    m->exited = false;
    return true;
}
int boot_erase_step(boot_manager_t *m) {
    if (!m->erasing) {
        return -1;
    }
    if (!m->flash.erase(m->flash.user, boot_slot_address(m->download_slot) + m->erase_pos)) {
        m->erasing = false;
        return -1;
    }
    m->erase_pos += BCM_SECTOR_SIZE;
    if (m->erase_pos == BCM_SLOT_SIZE) {
        m->erasing = false;
        m->erased = true;
        return 1;
    }
    return 0;
}
bool boot_request_download(boot_manager_t *m, uint32_t address, uint32_t length) {
    if (!m->erased || m->erasing || m->downloading ||
        address != boot_slot_address(m->download_slot) || length < 1024U ||
        length > BCM_SLOT_SIZE) {
        return false;
    }
    m->download_size = length;
    m->download_pos = 0U;
    m->last_sequence = 0U;
    m->last_length = 0U;
    m->downloading = true;
    m->exited = false;
    return true;
}
bool boot_transfer(boot_manager_t *m, uint8_t sequence, const uint8_t *data, size_t length) {
    uint8_t padded[128];
    size_t size;
    if (!m->downloading || data == NULL || length == 0U || length > 128U) {
        return false;
    }
    if (m->last_length && sequence == m->last_sequence) {
        return length == m->last_length && bcm_crc32(data, length) == m->last_block_crc;
    }
    if (sequence != (uint8_t)(m->last_sequence + 1U) ||
        length > m->download_size - m->download_pos) {
        return false;
    }
    if ((length & 7U) && m->download_pos + length != m->download_size) {
        return false;
    }
    size = (length + 7U) & ~7U;
    memset(padded, 0xFF, sizeof(padded));
    memcpy(padded, data, length);
    if (!m->flash.program(m->flash.user, boot_slot_address(m->download_slot) + m->download_pos,
                          padded, size)) {
        return false;
    }
    m->download_pos += (uint32_t)length;
    m->last_sequence = sequence;
    m->last_length = (uint16_t)length;
    m->last_block_crc = bcm_crc32(data, length);
    return true;
}
bool boot_transfer_exit(boot_manager_t *m) {
    if (!m->downloading || m->download_pos != m->download_size) {
        return false;
    }
    m->downloading = false;
    m->exited = true;
    return true;
}
bool boot_verify_candidate(boot_manager_t *m, uint32_t crc, uint32_t version) {
    unsigned slot = m->download_slot;
    if (!m->exited || slot > 1U) {
        return false;
    }
    m->image[slot].length = m->download_size;
    m->image[slot].crc = crc;
    m->image[slot].version = version;
    if (!boot_image_valid(m, slot)) {
        m->image[slot].length = 0U;
        return false;
    }
    m->pending = (uint8_t)slot;
    m->tried = 0U;
    if (!m->valid) {
        m->active = (uint8_t)(slot ^ 1U);
    }
    return boot_store(m);
}
