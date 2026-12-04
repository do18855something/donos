// DONOS 最小网络栈: ARP + IPv4 + UDP + DHCP
#include "donos.h"

namespace net {

#define ETH_ALEN 6
#define ETH_HDR 14
#define IP_HDR 20
#define UDP_HDR 8

struct EthHdr {
    uint8_t dst[6];
    uint8_t src[6];
    uint16_t type;
} __attribute__((packed));

struct ArpHdr {
    uint16_t htype, ptype;
    uint8_t hlen, plen;
    uint16_t op;
    uint8_t sha[6];
    uint32_t spa;
    uint8_t tha[6];
    uint32_t tpa;
} __attribute__((packed));

struct IpHdr {
    uint8_t  vihl;
    uint8_t  tos;
    uint16_t len;
    uint16_t id;
    uint16_t frag;
    uint8_t  ttl;
    uint8_t  proto;
    uint16_t csum;
    uint32_t src;
    uint32_t dst;
} __attribute__((packed));

struct UdpHdr {
    uint16_t sport, dport;
    uint16_t len, csum;
} __attribute__((packed));

struct DhcpMsg {
    uint8_t  op, htype, hlen, hops;
    uint32_t xid;
    uint16_t secs, flags;
    uint32_t ciaddr, yiaddr, siaddr, giaddr;
    uint8_t  chaddr[16];
    uint8_t  sname[64];
    uint8_t  file[128];
    uint32_t magic;
    uint8_t  options[312];
} __attribute__((packed));

static uint32_t g_ip = 0, g_mask = 0, g_gw = 0, g_dns = 0;
static uint8_t  g_gw_mac[6];
static int      g_ok = 0;
static const uint8_t *g_mac = 0;

static inline uint16_t htons(uint16_t v) { return (uint16_t)((v >> 8) | (v << 8)); }
static inline uint32_t htonl(uint32_t v) {
    return ((v & 0xFF) << 24) | ((v & 0xFF00) << 8) | ((v >> 8) & 0xFF00) | (v >> 24);
}

static uint16_t csum16(const void *data, int len) {
    const uint16_t *p = (const uint16_t *)data;
    uint32_t sum = 0;
    while (len > 1) { sum += *p++; len -= 2; }
    if (len) sum += *(const uint8_t *)p;
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return (uint16_t)~sum;
}

uint32_t my_ip() { return g_ip; }
uint32_t gateway() { return g_gw; }
uint32_t netmask() { return g_mask; }
uint32_t dns() { return g_dns; }
bool ok() { return g_ok; }
const uint8_t *gw_mac() { return g_gw_mac; }

static int send_frame(const uint8_t *dst, uint16_t type, const void *payload, int len) {
    static uint8_t buf[1600];
    if (len + ETH_HDR > 1600) return 0;
    EthHdr *e = (EthHdr *)buf;
    memcpy(e->dst, dst, 6);
    memcpy(e->src, g_mac, 6);
    e->type = htons(type);
    memcpy(buf + ETH_HDR, payload, len);
    return e1000::send(buf, (uint16_t)(ETH_HDR + len)) ? 1 : 0;
}

// ---- ARP ----
static int arp_lookup(uint32_t ip, uint8_t *mac) {
    static uint8_t frame[1600];
    ArpHdr req;
    memset(&req, 0, sizeof(req));
    req.htype = htons(1);
    req.ptype = htons(0x0800);
    req.hlen = 6; req.plen = 4;
    req.op = htons(1);
    memcpy(req.sha, g_mac, 6);
    req.spa = g_ip;
    req.tpa = ip;

    uint8_t bcast[6] = { 0xFF,0xFF,0xFF,0xFF,0xFF,0xFF };
    send_frame(bcast, 0x0806, &req, sizeof(req));

    for (int tries = 0; tries < 25; tries++) {
        int n = e1000::recv(frame, sizeof(frame));
        if (n < ETH_HDR + (int)sizeof(ArpHdr)) { plat_sleep_ms(5); continue; }
        EthHdr *e = (EthHdr *)frame;
        if (htons(e->type) != 0x0806) continue;
        ArpHdr *a = (ArpHdr *)(frame + ETH_HDR);
        if (htons(a->op) == 2 && a->spa == ip) {
            memcpy(mac, a->sha, 6);
            return 1;
        }
        plat_sleep_ms(5);
    }
    return 0;
}

// ---- DHCP ----
static int dhcp_discover() {
    static uint8_t frame[1600];
    uint8_t pkt[600];
    memset(pkt, 0, sizeof(pkt));
    DhcpMsg *d = (DhcpMsg *)pkt;
    d->op = 1;
    d->htype = 1;
    d->hlen = 6;
    d->xid = htonl(0x3903F326);
    d->flags = htons(0x8000);
    memcpy(d->chaddr, g_mac, 6);
    d->magic = htonl(0x63825363);
    uint8_t *o = d->options;
    *o++ = 53; *o++ = 1; *o++ = 1;          // DHCP DISCOVER
    *o++ = 55; *o++ = 3; *o++ = 1; *o++ = 3; *o++ = 6;   // param list
    *o++ = 255;

    // UDP
    UdpHdr u;
    u.sport = htons(68); u.dport = htons(67);
    u.len = htons((uint16_t)(sizeof(UdpHdr) + 240 + 16));
    u.csum = 0;
    uint8_t udp[700];
    memcpy(udp, &u, sizeof(u));
    memcpy(udp + sizeof(u), pkt, 240 + 16);

    // IP
    IpHdr ip;
    memset(&ip, 0, sizeof(ip));
    ip.vihl = 0x45;
    ip.len = htons((uint16_t)(IP_HDR + sizeof(UdpHdr) + 240 + 16));
    ip.ttl = 64;
    ip.proto = 17;
    ip.src = 0;
    ip.dst = 0xFFFFFFFF;
    ip.csum = csum16(&ip, IP_HDR);

    uint8_t ipkt[800];
    memcpy(ipkt, &ip, IP_HDR);
    memcpy(ipkt + IP_HDR, udp, sizeof(UdpHdr) + 240 + 16);

    uint8_t bcast[6] = { 0xFF,0xFF,0xFF,0xFF,0xFF,0xFF };
    send_frame(bcast, 0x0800, ipkt, IP_HDR + sizeof(UdpHdr) + 240 + 16);

    for (int tries = 0; tries < 40; tries++) {
        int n = e1000::recv(frame, sizeof(frame));
        if (n < ETH_HDR + IP_HDR + UDP_HDR) { plat_sleep_ms(5); continue; }
        EthHdr *e = (EthHdr *)frame;
        if (htons(e->type) != 0x0800) continue;
        IpHdr *ip2 = (IpHdr *)(frame + ETH_HDR);
        if (ip2->proto != 17) continue;
        UdpHdr *u2 = (UdpHdr *)(frame + ETH_HDR + IP_HDR);
        if (htons(u2->dport) != 68) continue;
        DhcpMsg *d2 = (DhcpMsg *)(frame + ETH_HDR + IP_HDR + UDP_HDR);
        if (d2->magic != htonl(0x63825363)) continue;
        // 解析 options
        uint8_t *op = d2->options;
        int type = 0;
        uint32_t mask = 0, gw = 0, dns = 0;
        while (op < d2->options + 300 && *op != 255) {
            uint8_t t = op[0], l = op[1];
            if (t == 53 && l == 1) type = op[2];
            else if (t == 1 && l == 4) memcpy(&mask, op + 2, 4);
            else if (t == 3 && l == 4) memcpy(&gw, op + 2, 4);
            else if (t == 6 && l == 4) memcpy(&dns, op + 2, 4);
            op += 2 + l;
        }
        if (type == 2 || type == 5) {   // OFFER/ACK
            g_ip = d2->yiaddr;
            g_mask = mask; g_gw = gw; g_dns = dns;
            g_ok = 1;
            return 1;
        }
        plat_sleep_ms(5);
    }
    return 0;
}

bool init() {
    if (!e1000::present()) return false;
    g_mac = e1000::mac();
    g_ok = 0;
    if (dhcp_discover()) {
        con::puts("net: dhcp ok\n");
        if (arp_lookup(g_gw, g_gw_mac)) con::puts("net: arp gw ok\n");
        else con::puts("net: arp gw failed\n");
        return 1;
    }
    con::puts("net: dhcp timeout, using static 10.0.2.15\n");
    // 兜底: QEMU user-net 的固定地址
    g_ip = 0x0F02000A;      // 10.0.2.15
    g_mask = 0x00FFFFFF;    // 255.255.255.0
    g_gw = 0x0202000A;      // 10.0.2.2
    g_dns = 0x0302000A;     // 10.0.2.3
    g_ok = 1;
    if (arp_lookup(g_gw, g_gw_mac)) con::puts("net: arp gw ok (static)\n");
    else con::puts("net: arp gw failed (static)\n");
    return 1;
}


// ---- DNS ----
uint32_t dns_resolve(const char *name, int timeout_ms) {
    static uint8_t q[512];
    memset(q, 0, sizeof(q));
    int n = 0;
    q[n++] = 0x12; q[n++] = 0x34;      // id
    q[n++] = 0x01; q[n++] = 0x00;      // flags: RD
    q[n++] = 0x00; q[n++] = 0x01;      // qdcount
    q[n++] = 0; q[n++] = 0; q[n++] = 0; q[n++] = 0;
    q[n++] = 0; q[n++] = 0;
    // qname
    const char *p = name;
    while (*p) {
        const char *dot = p;
        while (*dot && *dot != '.') dot++;
        int len = (int)(dot - p);
        if (len > 63) return 0;
        q[n++] = (uint8_t)len;
        memcpy(q + n, p, len);
        n += len;
        p = (*dot == '.') ? dot + 1 : dot;
    }
    q[n++] = 0;
    q[n++] = 0x00; q[n++] = 0x01;      // A
    q[n++] = 0x00; q[n++] = 0x01;      // IN

    // UDP -> DNS
    uint8_t frame[1600];
    UdpHdr u; u.sport = htons(50000); u.dport = htons(53);
    u.len = htons((uint16_t)(sizeof(UdpHdr) + n)); u.csum = 0;
    IpHdr ip; memset(&ip, 0, sizeof(ip));
    ip.vihl = 0x45; ip.len = htons((uint16_t)(IP_HDR + sizeof(UdpHdr) + n));
    ip.ttl = 64; ip.proto = 17; ip.src = g_ip; ip.dst = g_dns;
    ip.csum = csum16(&ip, IP_HDR);
    uint8_t pkt[800];
    memcpy(pkt, &ip, IP_HDR);
    memcpy(pkt + IP_HDR, &u, sizeof(u));
    memcpy(pkt + IP_HDR + sizeof(u), q, n);
    {
        con::printf("dns: query len=%d ip=%u.%u.%u.%u\n", n,
                    g_dns & 0xFF, (g_dns >> 8) & 0xFF, (g_dns >> 16) & 0xFF, (g_dns >> 24) & 0xFF);
        for (int i = 0; i < n && i < 40; i++) con::printf("%02x", q[i]);
        con::putc('\n');
    }
    if (!send_frame(g_gw_mac, 0x0800, pkt, IP_HDR + sizeof(UdpHdr) + n)) return 0;

    for (int t = 0; t < timeout_ms / 5; t++) {
        int len = e1000::recv(frame, sizeof(frame));
        if (len < ETH_HDR + IP_HDR + UDP_HDR) { plat_sleep_ms(5); continue; }
        EthHdr *e = (EthHdr *)frame;
        if (htons(e->type) != 0x0800) continue;
        IpHdr *ip2 = (IpHdr *)(frame + ETH_HDR);
        if (ip2->proto != 17) continue;
        UdpHdr *u2 = (UdpHdr *)(frame + ETH_HDR + IP_HDR);
        if (htons(u2->sport) != 53) continue;
        uint8_t *ans = frame + ETH_HDR + IP_HDR + UDP_HDR;
        int alen = len - ETH_HDR - IP_HDR - UDP_HDR;
        if (alen < 12) continue;
        int ancount = (ans[6] << 8) | ans[7];
        {
            con::printf("dns: rx %d bytes, ancount=%d: ", alen, ancount);
            for (int i = 0; i < 24 && i < alen; i++) con::printf("%02x", ans[i]);
            con::putc('\n');
        }
        int off = 12;
        while (off < alen && ans[off]) { off += ans[off] + 1; }
        off += 5;   // 结束符 + type + class
        for (int i = 0; i < ancount && off + 16 <= alen; i++) {
            if ((ans[off] & 0xC0) == 0xC0) off += 2;
            else { while (off < alen && ans[off]) off += ans[off] + 1; off++; }
            int type = (ans[off] << 8) | ans[off + 1];
            int rdlen = (ans[off + 8] << 8) | ans[off + 9];
            off += 10;
            if (type == 1 && rdlen == 4) {
                uint32_t ip = (uint32_t)ans[off] | ((uint32_t)ans[off+1] << 8) |
                              ((uint32_t)ans[off+2] << 16) | ((uint32_t)ans[off+3] << 24);
                return ip;
            }
            off += rdlen;
        }
    }
    return 0;
}

// ---- TCP (单连接, 阻塞式) ----
static uint32_t g_seq = 0x1000, g_ack = 0;
static uint16_t g_sport = 40000;
static int g_tcp_state = 0;   // 0=closed 1=syn_sent 2=established

static int tcp_send_seg(uint32_t dst, uint16_t dport, uint8_t flags,
                        uint32_t seq, uint32_t ack, const void *data, int len) {
    static uint8_t pkt[1600];
    struct TcpHdr {
        uint16_t sport, dport;
        uint32_t seq, ack;
        uint8_t off, flags;
        uint16_t win, csum, urg;
    } __attribute__((packed)) t;
    memset(&t, 0, sizeof(t));
    t.sport = htons(g_sport); t.dport = htons(dport);
    t.seq = htonl(seq); t.ack = htonl(ack);
    t.off = (sizeof(t) / 4) << 4;
    t.flags = flags;
    t.win = htons(8192);

    IpHdr ip; memset(&ip, 0, sizeof(ip));
    ip.vihl = 0x45;
    ip.len = htons((uint16_t)(IP_HDR + sizeof(t) + len));
    ip.ttl = 64; ip.proto = 6; ip.src = g_ip; ip.dst = dst;
    ip.csum = csum16(&ip, IP_HDR);

    memcpy(pkt, &ip, IP_HDR);
    memcpy(pkt + IP_HDR, &t, sizeof(t));
    if (len) memcpy(pkt + IP_HDR + sizeof(t), data, len);

    // TCP 校验和: 伪头部 + TCP 段
    {
        static uint8_t tmp[1600];
        int seglen = (int)sizeof(t) + len;
        uint32_t sum = 0;
        uint8_t pseudo[12];
        memcpy(pseudo + 0, &g_ip, 4);
        memcpy(pseudo + 4, &dst, 4);
        pseudo[8] = 0; pseudo[9] = 6;
        pseudo[10] = (uint8_t)(seglen >> 8); pseudo[11] = (uint8_t)seglen;
        for (int i = 0; i < 12; i += 2) sum += (uint16_t)((pseudo[i] << 8) | pseudo[i+1]);
        int n2 = seglen;
        const uint8_t *sp = pkt + IP_HDR;
        for (int i = 0; i + 1 < n2; i += 2) sum += (uint16_t)((sp[i] << 8) | sp[i+1]);
        if (n2 & 1) sum += (uint16_t)(sp[n2-1] << 8);
        while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
        uint16_t cs = (uint16_t)~sum;
        pkt[IP_HDR + 16] = (uint8_t)(cs >> 8);
        pkt[IP_HDR + 17] = (uint8_t)cs;
    }
    return send_frame(g_gw_mac, 0x0800, pkt, IP_HDR + sizeof(t) + len) ? 1 : 0;
}

bool tcp_connect(uint32_t dst, uint16_t dport, int timeout_ms) {
    g_sport = (uint16_t)(40000 + (g_seq & 0xFFF));
    g_tcp_state = 1;
    g_seq = 0x10000000 + (g_seq & 0xFFFF);
    tcp_send_seg(dst, dport, 0x02, g_seq, 0, 0, 0);   // SYN
    g_seq++;

    static uint8_t frame[1600];
    for (int t = 0; t < timeout_ms / 5; t++) {
        int len = e1000::recv(frame, sizeof(frame));
        if (len < ETH_HDR + IP_HDR + 20) { plat_sleep_ms(5); continue; }
        EthHdr *e = (EthHdr *)frame;
        if (htons(e->type) != 0x0800) continue;
        IpHdr *ip2 = (IpHdr *)(frame + ETH_HDR);
        if (ip2->proto != 6 || ip2->src != dst) continue;
        uint8_t *seg = frame + ETH_HDR + IP_HDR;
        int seg_off = (seg[12] >> 4) * 4;
        uint8_t flags = seg[13];
        if (!(flags & 0x10)) continue;         // 无 ACK
        if (flags & 0x02) {                    // SYN-ACK
            g_ack = ((uint32_t)seg[4] << 24 | (uint32_t)seg[5] << 16 |
                     (uint32_t)seg[6] << 8 | seg[7]) + 1;
            tcp_send_seg(dst, dport, 0x10, g_seq, g_ack, 0, 0);   // ACK
            g_tcp_state = 2;
            return true;
        }
        plat_sleep_ms(5);
    }
    g_tcp_state = 0;
    return false;
}

bool tcp_send_data(uint32_t dst, uint16_t dport, const void *data, int len) {
    if (g_tcp_state != 2) return false;
    tcp_send_seg(dst, dport, 0x18, g_seq, g_ack, data, len);   // PSH|ACK
    g_seq += (uint32_t)len;
    return true;
}

int tcp_recv_data(void *buf, int max, int timeout_ms) {
    static uint8_t frame[1600];
    for (int t = 0; t < timeout_ms / 5; t++) {
        int len = e1000::recv(frame, sizeof(frame));
        if (len < ETH_HDR + IP_HDR + 20) { plat_sleep_ms(5); continue; }
        EthHdr *e = (EthHdr *)frame;
        if (htons(e->type) != 0x0800) continue;
        IpHdr *ip2 = (IpHdr *)(frame + ETH_HDR);
        if (ip2->proto != 6) continue;
        uint8_t *seg = frame + ETH_HDR + IP_HDR;
        int seg_off = (seg[12] >> 4) * 4;
        int plen = len - ETH_HDR - IP_HDR - seg_off;
        if (plen <= 0) continue;
        int n = plen < max ? plen : max;
        memcpy(buf, seg + seg_off, n);
        return n;
    }
    return 0;
}

} // namespace net
