/* Area Play - Transfert de jeux entre appareils Area Play. Partie de main.c (incluse par lui, ne pas compiler seule). */
/* ======================================================================
 *  Transfert de jeux (1.3) : entre deux appareils qui ont Area Play ouvert sur cet ecran (Reglages > Reseau),
 *  dans les deux sens. Protocole commun a toutes les editions d'Area Play :
 *   - recherche : datagramme UDP "APXF?" + carte d'identite en diffusion sur le port 7712 ; chaque appareil repond
 *     par sa carte {"ap":1,"name":...,"plat":"vita"|"android"|...,"port":7713} et note aussi le demandeur.
 *   - HTTP sur le port annonce :
 *       GET  /xf/list                  -> {"ap":1,"name","plat","free","acc":[systemes acceptes],
 *                                          "games":[{"i":id,"s":systeme,"n":titre,"z":taille,"m":fichier du jeu,
 *                                                    "f":[[chemin,taille],...]} ou "d":1 (liste par /xf/files)]}
 *       GET  /xf/files?i=<id>          -> {"f":[[chemin,taille],...]}
 *       GET  /xf/get?i=<id>&p=<chemin> -> le fichier
 *       POST /xf/put?s=<sys>&p=<chemin>&z=<taille> (corps = le fichier) -> {"ok":true} ; remplace un fichier du meme nom
 *       POST /xf/done?s=vita&i=<ID>    -> jeu Vita recu en entier : installe par l'installateur du systeme
 *   Systeme = identifiant commun (ps1, psp, snes, gba... ; vita = jeu PS Vita). Chemin = relatif au dossier du systeme
 *   (ROM : dossier de ROM du systeme ; psp : pspemu/ISO ; vita : ux0:app), separateur "/".
 *  Recevoir = GET de chaque fichier ; envoyer = POST de chaque fichier. Remplacer / Passer : choisi avant.
 * ====================================================================== */

#define XF_DISC_PORT 7712
#define XF_HTTP_PORT 7713
#define XF_MAXI 1000   /* jeux par cote */
#define XF_MAXF 4000   /* fichiers par cote (jeux en fichiers) */
#define XF_JOBF 8000   /* fichiers d'un jeu Vita (liste du transfert) */
#define XF_MAXP 8      /* appareils trouves */
#define XF_BUF (256 * 1024)
#define XF_TMP "ux0:temp/apxf"

typedef struct {
  char rel[128];
  long long size;
} XfFile;
typedef struct {
  char id[200], sys[12], title[64], main[64], base[96];
  long long size;
  int f0, fn; /* fichiers dans le tableau du cote */
  int dir;    /* 1 = dossier (jeu Vita) : fichiers demandes au moment du transfert */
  /* jeu en EBOOT : son dossier reel (rdir, sous base) est annonce sous le nom du jeu (vdir) ; "" = chemins reels */
  char rdir[64], vdir[64];
} XfItem;
typedef struct {
  char name[48], plat[12];
  long long free;
  char acc[64][12];
  int accn;
  XfItem *it;
  int n;
  XfFile *f;
  int fn;
} XfSide;
typedef struct {
  char name[48], plat[12], ip[20];
  int port;
} XfPeer;

static int xf_open;  /* ecran ouvert */
static int xf_step;  /* 0 appareils, 1 listes, 2 confirmation, 3 deja la-bas, 4 transfert */
static unsigned xf_ui; /* change a chaque touche utile (son de deplacement) */
static volatile int xf_run; /* serveur et recherche actifs */
static SceUID xf_srv_th = -1, xf_disc_th = -1;
static volatile int xf_ls = -1, xf_us = -1;
static char xf_myip[20];
static XfPeer xf_peers[XF_MAXP];
static volatile int xf_npeers;
static int xf_psel;
static XfPeer xf_peer;
static XfSide xf_mine, xf_theirs, xf_next; /* xf_next : liste de l'autre en cours de lecture, echangee ensuite */
static volatile int xf_mine_ready, xf_theirs_ready, xf_next_ready, xf_loading;
static char xf_err[120];
static int xf_col, xf_sel[2], xf_sysf;
static unsigned char xf_chk[2][XF_MAXI];
static char xf_sys[40][12];
static int xf_nsys;
static unsigned char *xf_sbuf, *xf_cbuf; /* serveur, client */
static XfFile *xf_ftmp; /* fichiers d'un jeu Vita demandes par l'autre appareil */

/* transfert en cours */
static volatile int xf_job, xf_job_send, xf_cancel, xf_bg, xf_done_n, xf_job_end;
static int xf_job_items[XF_MAXI], xf_job_n;
static unsigned char xf_skip[XF_MAXI];
static int xf_conf[XF_MAXI], xf_confn, xf_confat;
static volatile long long xf_all_got, xf_all_tot;
static volatile unsigned long long xf_t0;
static char xf_cur[64], xf_job_err[120];
/* reception (l'autre appareil nous envoie) */
static volatile int xf_rx_busy;
static char xf_rx_name[64];
static volatile long long xf_rx_got, xf_rx_tot;
/* envoi a la demande de l'autre (il recoit un jeu d'ici) : jeu en cours, octets envoyes */
static char xf_tx_name[64], xf_tx_id[200], xf_rx_game[64];
static volatile long long xf_rx_sum; /* octets recus pour le jeu en cours (tous ses fichiers) */
static volatile long long xf_tx_got, xf_tx_tot;
static volatile long long xf_rx_gtot;              /* taille du jeu recu (annoncee par l'envoyeur, -1 inconnue) */
static volatile unsigned long long xf_rx_t0, xf_tx_t0; /* debut du jeu en cours : vitesse et temps restant */
static volatile unsigned long long xf_tx_last, xf_rx_last; /* derniere activite (us) */
/* L'autre appareil envoie ou recoit par nous (ces 3 dernieres secondes) : l'ecran doit rester ouvert. */
static int xf_remote_busy(void) {
  unsigned long long now = sceKernelGetProcessTimeWide();
  return xf_rx_busy || (xf_rx_last && now - xf_rx_last < 3000000ULL) || (xf_tx_last && now - xf_tx_last < 3000000ULL);
}
static volatile int xf_need_rescan;
static int xf_rescan_req;
static volatile int xf_peer_left; /* l'autre appareil a quitte l'ecran */ /* oui a "Scanner la bibliotheque ?" en quittant : la boucle principale relit les jeux */

/* ---- systemes : identifiant commun <-> systeme ajoute dans Area Play (nom simplifie du dossier) ---- */
static const struct {
  const char *key, *names;
} xf_keys[] = {{"ps1", "ps1 psx psone playstation playstation1"},
               {"snes", "snes supernintendo superfamicom sfc supernes"},
               {"nes", "nes famicom nintendo nintendoentertainmentsystem"},
               {"gba", "gba gameboyadvance"},
               {"gbc", "gbc gameboycolor"},
               {"gb", "gb gameboy"},
               {"md", "megadrive genesis md segagenesis segamegadrive"},
               {"sms", "mastersystem sms segamastersystem"},
               {"gg", "gamegear gg segagamegear"},
               {"segacd", "megacd segacd mcd segamegacd"},
               {"32x", "32x sega32x"},
               {"pce", "pcengine turbografx pce tg16 turbografx16 supergrafx"},
               {"pcecd", "pcecd pcenginecd tgcd turbografxcd"},
               {"ngp", "neogeopocket ngp ngpc neogeopocketcolor"},
               {"ws", "wonderswan ws wsc wonderswancolor"},
               {"a2600", "atari2600 a2600 2600"},
               {"a7800", "atari7800 a7800 7800"},
               {"a5200", "atari5200 a5200 5200"},
               {"lynx", "lynx atarilynx"},
               {"vb", "virtualboy vb"},
               {"arcade", "arcade mame fbneo fba fbalpha neogeo cps cps1 cps2 cps3"},
               {"n64", "n64 nintendo64 ultra64"},
               {"dc", "dreamcast dc segadreamcast"},
               {"nds", "ds nds nintendods"},
               {"3ds", "3ds n3ds nintendo3ds"},
               {"ngcd", "neogeocd ngcd"}};
static const char *xf_key_of_slot(int k) {
  if (k < 0 || k >= MAX_CUSTOM_SYS || !SLOT_USED(k)) return NULL;
  for (int i = 0; i < LEN(xf_keys); ++i)
    if (word_in(xf_keys[i].names, slot_file[k], 0)) return xf_keys[i].key;
  return NULL;
}
static int xf_slot_of_key(const char *key) {
  for (int k = 0; k < MAX_CUSTOM_SYS; ++k) {
    const char *kk = xf_key_of_slot(k);
    if (kk && !strcmp(kk, key) && rom_core_of(k)) return k;
  }
  return -1;
}
static const char *xf_sys_name(const char *key) {
  static const struct {
    const char *k, *n;
  } names[] = {{"vita", "PS Vita"}, {"psp", "PSP"}, {"ps1", "PlayStation"}, {"snes", "Super Nintendo"}, {"nes", "NES"},
               {"gba", "Game Boy Advance"}, {"gbc", "Game Boy Color"}, {"gb", "Game Boy"}, {"md", "Mega Drive"},
               {"sms", "Master System"}, {"gg", "Game Gear"}, {"segacd", "Mega-CD"}, {"32x", "32X"}, {"pce", "PC Engine"},
               {"pcecd", "PC Engine CD"}, {"ngp", "Neo Geo Pocket"}, {"ws", "WonderSwan"}, {"a2600", "Atari 2600"},
               {"a7800", "Atari 7800"}, {"a5200", "Atari 5200"}, {"lynx", "Atari Lynx"}, {"vb", "Virtual Boy"},
               {"arcade", "Arcade"}, {"n64", "Nintendo 64"}, {"dc", "Dreamcast"}, {"nds", "Nintendo DS"},
               {"3ds", "Nintendo 3DS"}, {"ngcd", "Neo Geo CD"}, {"gc", "GameCube"}, {"wii", "Wii"}, {"ps2", "PlayStation 2"},
               {"saturn", "Saturn"}, {"switch", "Nintendo Switch"}, {"wiiu", "Wii U"}};
  for (int i = 0; i < LEN(names); ++i)
    if (!strcmp(names[i].k, key)) return names[i].n;
  return key;
}
static const char *xf_chip(const char *key) {
  static char b[16];
  if (!strcmp(key, "vita")) return "Vita";
  if (!strcmp(key, "ps1")) return "PS1";
  if (!strcmp(key, "md")) return "MD";
  if (!strcmp(key, "gc")) return "GC";
  if (strlen(key) <= 4) {
    int i = 0;
    for (; key[i] && i < 15; ++i) b[i] = (char)((key[i] >= 'a' && key[i] <= 'z') ? key[i] - 32 : key[i]);
    b[i] = 0;
    return b;
  }
  return xf_sys_name(key);
}

/* ---- petits outils ---- */
static long long xf_fsize(const char *p) {
  SceIoStat st;
  return sceIoGetstat(p, &st) < 0 ? -1 : st.st_size;
}
static const char *xf_base_name(const char *p) {
  const char *b = strrchr(p, '/');
  return b ? b + 1 : p;
}
/* Chemin relatif sur : segments non vides, sans "..", sans caractere interdit. */
static int xf_rel_ok(const char *rel) {
  if (!rel[0] || rel[0] == '/' || strlen(rel) >= 127) return 0;
  const char *s = rel;
  while (*s) {
    const char *e = strchr(s, '/');
    int l = e ? (int)(e - s) : (int)strlen(s);
    if (l == 0 || s[0] == '.') return 0;
    for (int i = 0; i < l; ++i)
      if ((unsigned char)s[i] < 32 || strchr(":*?\"<>|\\", s[i])) return 0;
    if (s[l - 1] == ' ') return 0;
    s += l;
    if (*s == '/') ++s;
  }
  return 1;
}
static int xf_add_file(XfSide *s, int cap, const char *rel, long long sz) {
  if (s->fn >= cap) return 0;
  snprintf(s->f[s->fn].rel, sizeof(s->f[0].rel), "%s", rel);
  s->f[s->fn].size = sz;
  ++s->fn;
  return 1;
}
/* Fichiers de base/rel (dossier), rel comme prefixe ; depth : profondeur restante. */
static void xf_walk(XfSide *s, int cap, const char *base, const char *rel, int depth) {
  char p[300], r[160];
  snprintf(p, sizeof(p), "%s/%s", base, rel);
  SceUID d = sceIoDopen(p);
  if (d < 0) return;
  SceIoDirent ent;
  for (;;) {
    memset(&ent, 0, sizeof(ent));
    if (sceIoDread(d, &ent) <= 0) break;
    if (!strcmp(ent.d_name, ".") || !strcmp(ent.d_name, "..")) continue;
    if (snprintf(r, sizeof(r), "%s/%s", rel, ent.d_name) >= 127) continue;
    if (SCE_S_ISDIR(ent.d_stat.st_mode)) {
      if (depth > 0) xf_walk(s, cap, base, r, depth - 1);
    } else if (!xf_add_file(s, cap, r, ent.d_stat.st_size)) break;
  }
  sceIoDclose(d);
}
static long long xf_dir_size(const char *p, int depth) {
  long long t = 0;
  char c[300];
  SceUID d = sceIoDopen(p);
  if (d < 0) return 0;
  SceIoDirent ent;
  for (;;) {
    memset(&ent, 0, sizeof(ent));
    if (sceIoDread(d, &ent) <= 0) break;
    if (!strcmp(ent.d_name, ".") || !strcmp(ent.d_name, "..")) continue;
    if (SCE_S_ISDIR(ent.d_stat.st_mode)) {
      snprintf(c, sizeof(c), "%s/%s", p, ent.d_name);
      if (depth > 0) t += xf_dir_size(c, depth - 1);
    } else {
      t += ent.d_stat.st_size;
    }
  }
  sceIoDclose(d);
  return t;
}

/* Fichiers cites par un .cue (FILE "x"), un .gdi (5e colonne) ou un .m3u (une ligne par disque). */
static int xf_companions(const char *path, char out[][128], int max) {
  int n = 0, ext = ends_with_ci(path, ".cue") ? 1 : ends_with_ci(path, ".gdi") ? 2 : ends_with_ci(path, ".m3u") ? 3 : 0;
  if (!ext) return 0;
  SceUID f = sceIoOpen(path, SCE_O_RDONLY, 0);
  if (f < 0) return 0;
  static char t[16384];
  int len = sceIoRead(f, t, sizeof(t) - 1);
  sceIoClose(f);
  if (len <= 0) return 0;
  t[len] = 0;
  char *line = t;
  int ln = 0;
  while (line && *line && n < max) {
    char *e = strpbrk(line, "\r\n");
    if (e) *e = 0;
    char nm[128] = "";
    if (ext == 1) {
      char *q = strstr(line, "FILE");
      if (!q) q = strstr(line, "file");
      if (q && (q = strchr(q, '"'))) {
        char *q2 = strchr(q + 1, '"');
        if (q2) snprintf(nm, sizeof(nm), "%.*s", (int)(q2 - q - 1), q + 1);
      }
    } else if (ext == 2) {
      if (ln > 0) {
        char a[16], b[16], c[16], d[16], fn[128];
        if (sscanf(line, "%15s %15s %15s %15s %127s", a, b, c, d, fn) == 5) {
          char *q = fn;
          if (*q == '"') ++q;
          snprintf(nm, sizeof(nm), "%s", q);
          char *z = strchr(nm, '"');
          if (z) *z = 0;
        }
      }
    } else {
      while (*line == ' ' || *line == '\t') ++line;
      if (*line && *line != '#') snprintf(nm, sizeof(nm), "%s", line);
    }
    if (nm[0] && !strchr(nm, '/') && !strchr(nm, '\\')) snprintf(out[n++], 128, "%s", nm);
    ++ln;
    line = e ? e + 1 : NULL;
    while (line && (*line == '\r' || *line == '\n')) ++line;
  }
  return n;
}

/* ---- jeux de cette console ---- */
static void xf_add_acc(XfSide *s, const char *k) {
  for (int i = 0; i < s->accn; ++i)
    if (!strcmp(s->acc[i], k)) return;
  if (s->accn < 64) snprintf(s->acc[s->accn++], 12, "%s", k);
}
/* Nom du jeu utilisable comme nom de dossier (Android range le jeu sous ce nom). */
static void xf_clean_name(const char *in, char *out, int n) {
  int o = 0;
  for (const char *c = in; *c && o < n - 1; ++c) out[o++] = ((unsigned char)*c < 32 || strchr(":*?\"<>|\\/", *c)) ? ' ' : *c;
  while (o > 0 && (out[o - 1] == ' ' || out[o - 1] == '.')) --o;
  out[o] = 0;
  char *b = out;
  while (*b == ' ' || *b == '.') ++b;
  if (b != out) memmove(out, b, strlen(b) + 1);
}
/* Nom qui dit si le jeu est deja de l'autre cote : un EBOOT.PBP se reconnait a son dossier. */
static void xf_main_of(const char *rel, char *out, int n) {
  const char *b = xf_base_name(rel);
  if (!strcasecmp(b, "EBOOT.PBP") && b > rel) snprintf(out, n, "%s", rel);
  else snprintf(out, n, "%s", b);
}
/* Deja dans la liste (meme fichier : jeu en fichier et sa bulle) ? */
static int xf_has_src(const XfSide *s, const char *base, const char *rel) {
  for (int i = 0; i < s->n; ++i) {
    const XfItem *o = &s->it[i];
    if (o->fn > 0 && !strcasecmp(o->base, base) && !strcasecmp(s->f[o->f0].rel, rel)) return 1;
    if (o->rdir[0] && !strcasecmp(o->base, base) && !strncasecmp(rel, o->rdir, strlen(o->rdir)) && rel[strlen(o->rdir)] == '/') return 1;
  }
  return 0;
}
/* Jeu PSP ou PS1 en EBOOT.PBP : tout son dossier, annonce sous le nom du jeu ("Tekken 3/EBOOT.PBP"). */
static int xf_add_eboot(XfSide *s, XfItem *it, const char *pbp) {
  char folder[200];
  snprintf(folder, sizeof(folder), "%s", pbp);
  char *sl = strrchr(folder, '/');
  if (!sl) return 0;
  *sl = 0; /* dossier du jeu */
  sl = strrchr(folder, '/');
  if (!sl) return 0;
  *sl = 0; /* folder : dossier parent, sl + 1 : nom du dossier du jeu */
  const char *real = sl + 1;
  if (!real[0] || strlen(real) >= sizeof(it->rdir) || xf_has_src(s, folder, real)) return 0;
  snprintf(it->sys, sizeof(it->sys), "%s", pbp_is_ps1(pbp) ? "ps1" : "psp");
  snprintf(it->base, sizeof(it->base), "%s", folder);
  snprintf(it->rdir, sizeof(it->rdir), "%s", real);
  xf_clean_name(it->title, it->vdir, sizeof(it->vdir));
  if (!it->vdir[0]) snprintf(it->vdir, sizeof(it->vdir), "%s", real);
  int f1 = s->fn;
  xf_walk(s, XF_MAXF, folder, real, 3);
  size_t rl = strlen(real);
  for (int j = f1; j < s->fn; ++j) { /* chemins annonces sous le nom du jeu */
    char r[160];
    snprintf(r, sizeof(r), "%s%s", it->vdir, s->f[j].rel + rl);
    if (strlen(r) >= sizeof(s->f[j].rel) || !xf_rel_ok(r)) {
      s->fn = f1;
      return 0;
    }
    snprintf(s->f[j].rel, sizeof(s->f[j].rel), "%s", r);
  }
  for (int j = f1; j < s->fn; ++j) /* EBOOT.PBP en premier : c'est lui qui dit si le jeu est deja la-bas */
    if (!strcasecmp(xf_base_name(s->f[j].rel), "EBOOT.PBP") && j != f1) {
      XfFile t = s->f[f1];
      s->f[f1] = s->f[j];
      s->f[j] = t;
      break;
    }
  if (s->fn == f1) return 0;
  xf_main_of(s->f[f1].rel, it->main, sizeof(it->main));
  return 1;
}
/* Jeu derriere la bulle d'un jeu PSP ou PS1 : chemin du boot.bin d'Adrenaline Bubbles Manager,
 * sinon pspemu/PSP/GAME/<identifiant>/EBOOT.PBP (jeux du PlayStation Store). */
static int xf_bubble_game(const char *id, char *out, int n) {
  static const char *parts[] = {"ux0:", "uma0:", "imc0:", "xmc0:", "ur0:"};
  char p[200];
  unsigned char b[0x140];
  for (int i = 0; i < LEN(parts); ++i) {
    snprintf(p, sizeof(p), "%sapp/%s/data/boot.bin", parts[i], id);
    int r = read_file(p, b, sizeof(b));
    if (r >= 0x60) {
      int off = memcmp(b, "ABB", 3) == 0 && r >= 0x140 ? 0x40 : 0x20;
      snprintf(out, n, "%.*s", 159, (const char *)b + off);
      if ((ends_with_ci(out, ".iso") || ends_with_ci(out, ".cso") || ends_with_ci(out, ".pbp")) && file_exists(out)) return 1;
    }
  }
  for (int i = 0; i < LEN(parts); ++i) {
    snprintf(out, n, "%spspemu/PSP/GAME/%s/EBOOT.PBP", parts[i], id);
    if (file_exists(out)) return 1;
  }
  return 0;
}
/* Jeu PSP en fichier ISO / CSO, ou qu'il soit (le dossier du fichier sert de base). */
static int xf_add_iso(XfSide *s, XfItem *it, const char *path) {
  const char *p = strstr(path, "pspemu/ISO/");
  char base[160];
  const char *rel;
  if (p) {
    snprintf(base, sizeof(base), "%.*s", (int)(p - path) + 10, path);
    rel = p + 11;
  } else {
    rel = xf_base_name(path);
    if (rel == path) return 0;
    snprintf(base, sizeof(base), "%.*s", (int)(rel - path) - 1, path);
  }
  if (!xf_rel_ok(rel) || xf_has_src(s, base, rel)) return 0;
  snprintf(it->sys, sizeof(it->sys), "psp");
  snprintf(it->base, sizeof(it->base), "%s", base);
  snprintf(it->main, sizeof(it->main), "%s", xf_base_name(rel));
  return xf_add_file(s, XF_MAXF, rel, xf_fsize(path));
}
static void xf_scan_local(void) {
  XfSide *s = &xf_mine;
  s->n = s->fn = s->accn = 0;
  snprintf(s->name, sizeof(s->name), "PS Vita");
  snprintf(s->plat, sizeof(s->plat), "vita");
  s->free = tf_free_space("ux0:");
  xf_add_acc(s, "vita");
  xf_add_acc(s, "psp");
  for (int k = 0; k < MAX_CUSTOM_SYS; ++k)
    if (xf_slot_of_key(xf_key_of_slot(k) ? xf_key_of_slot(k) : "") == k) xf_add_acc(s, xf_key_of_slot(k));
  for (int i = 0; i < app_n && s->n < XF_MAXI; ++i) {
    const Game *g = &all_apps[i];
    XfItem *it = &s->it[s->n];
    memset(it, 0, sizeof(*it));
    snprintf(it->title, sizeof(it->title), "%s", g->title);
    it->f0 = s->fn;
    if (g->src_path[0] && ends_with_ci(g->src_path, "EBOOT.PBP") &&
        (strstr(g->src_path, "pspemu/PSP/GAME/") || strstr(g->src_path, "pspemu/psp/game/"))) { /* PSP ou PS1 en EBOOT */
      snprintf(it->id, sizeof(it->id), "%s", g->id);
      if (!xf_add_eboot(s, it, g->src_path)) continue;
    } else if (g->rom > 0) { /* jeu retro */
      int k = g->rom - 1;
      const char *key = xf_key_of_slot(k);
      char dir[160];
      if (!key || !rom_dir_of(k, dir, sizeof(dir), NULL)) continue;
      size_t dl = strlen(dir);
      if (strncasecmp(g->src_path, dir, dl) || g->src_path[dl] != '/') continue;
      const char *rel = g->src_path + dl + 1;
      snprintf(it->sys, sizeof(it->sys), "%s", key);
      snprintf(it->base, sizeof(it->base), "%s", dir);
      snprintf(it->id, sizeof(it->id), "%s", g->id);
      xf_main_of(rel, it->main, sizeof(it->main));
      const char *sl = strchr(rel, '/');
      if (sl) { /* jeu dans son dossier : tout le dossier, le fichier du jeu en premier */
        char sub[128];
        snprintf(sub, sizeof(sub), "%.*s", (int)(sl - rel), rel);
        xf_add_file(s, XF_MAXF, rel, xf_fsize(g->src_path));
        int f1 = s->fn;
        xf_walk(s, XF_MAXF, dir, sub, 3);
        for (int j = f1; j < s->fn; ++j) /* pas deux fois le fichier du jeu */
          if (!strcmp(s->f[j].rel, rel)) {
            s->f[j] = s->f[--s->fn];
            break;
          }
      } else {
        xf_add_file(s, XF_MAXF, rel, xf_fsize(g->src_path));
        static char comp[24][128];
        int nc = xf_companions(g->src_path, comp, 24);
        for (int c = 0; c < nc; ++c) {
          char p[300];
          snprintf(p, sizeof(p), "%s/%s", dir, comp[c]);
          long long z = xf_fsize(p);
          if (z < 0) continue;
          xf_add_file(s, XF_MAXF, comp[c], z);
          if (ends_with_ci(comp[c], ".cue")) { /* .m3u -> .cue -> .bin */
            static char comp2[24][128];
            int n2 = xf_companions(p, comp2, 24);
            for (int c2 = 0; c2 < n2; ++c2) {
              snprintf(p, sizeof(p), "%s/%s", dir, comp2[c2]);
              long long z2 = xf_fsize(p);
              if (z2 >= 0) xf_add_file(s, XF_MAXF, comp2[c2], z2);
            }
          }
        }
      }
    } else if (PSP_FILE(g) && (ends_with_ci(g->src_path, ".iso") || ends_with_ci(g->src_path, ".cso"))) { /* jeu PSP */
      snprintf(it->id, sizeof(it->id), "%s", g->id);
      if (!xf_add_iso(s, it, g->src_path)) continue;
    } else if (!g->rom && !g->src_path[0] && g->kind != KIND_VITA && g->kind != KIND_HB && g->id[0]) { /* bulle PSP / PS1 */
      char gp[200];
      if (!xf_bubble_game(g->id, gp, sizeof(gp))) continue;
      snprintf(it->id, sizeof(it->id), "%s", g->id);
      if (ends_with_ci(gp, ".pbp")) {
        if (!ends_with_ci(gp, "EBOOT.PBP") || !xf_add_eboot(s, it, gp)) continue;
      } else if (!xf_add_iso(s, it, gp)) continue;
    } else if (g->kind == KIND_VITA && g->id[0] && strcmp(g->id, own_id)) { /* jeu Vita : ux0:app/<ID> */
      char p[64];
      snprintf(p, sizeof(p), "ux0:app/%s", g->id);
      SceIoStat st;
      if (sceIoGetstat(p, &st) < 0) continue;
      snprintf(it->sys, sizeof(it->sys), "vita");
      snprintf(it->base, sizeof(it->base), "ux0:app");
      snprintf(it->id, sizeof(it->id), "%s", g->id);
      snprintf(it->main, sizeof(it->main), "%s", g->id);
      it->dir = 1;
      it->size = xf_dir_size(p, 12);
    } else {
      continue;
    }
    it->fn = s->fn - it->f0;
    if (!it->dir) {
      if (it->fn <= 0) continue;
      for (int j = 0; j < it->fn; ++j) it->size += s->f[it->f0 + j].size > 0 ? s->f[it->f0 + j].size : 0;
    }
    ++s->n;
  }
  char l[80];
  snprintf(l, sizeof(l), "transfert de jeux : %d jeux, %d fichiers", s->n, s->fn);
  log_line(l);
}
static int xf_scan_thread(SceSize a, void *p) {
  (void)a;
  (void)p;
  xf_scan_local();
  xf_mine_ready = 1;
  sceKernelExitDeleteThread(0);
  return 0;
}
static XfItem *xf_find(XfSide *s, const char *id) {
  for (int i = 0; i < s->n; ++i)
    if (!strcmp(s->it[i].id, id)) return &s->it[i];
  return NULL;
}

/* ---- lecteur JSON minimal (assez pour le protocole) ---- */
typedef struct {
  const char *p, *e;
} Js;
static void js_ws(Js *j) {
  while (j->p < j->e && (*j->p == ' ' || *j->p == '\n' || *j->p == '\r' || *j->p == '\t')) ++j->p;
}
static int js_ch(Js *j, char c) {
  js_ws(j);
  if (j->p < j->e && *j->p == c) {
    ++j->p;
    return 1;
  }
  return 0;
}
static int js_str(Js *j, char *out, int n) {
  js_ws(j);
  if (j->p >= j->e || *j->p != '"') return 0;
  ++j->p;
  int o = 0;
  while (j->p < j->e && *j->p != '"') {
    unsigned c = (unsigned char)*j->p++;
    if (c == '\\' && j->p < j->e) {
      char x = *j->p++;
      if (x == 'u' && j->e - j->p >= 4) {
        unsigned u = 0;
        for (int i = 0; i < 4; ++i) u = u * 16 + (unsigned)hexv(j->p[i]);
        j->p += 4;
        if (u >= 0xD800 && u < 0xDC00 && j->e - j->p >= 6 && j->p[0] == '\\' && j->p[1] == 'u') {
          unsigned lo = 0;
          for (int i = 0; i < 4; ++i) lo = lo * 16 + (unsigned)hexv(j->p[2 + i]);
          j->p += 6;
          u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00);
        }
        char b[4];
        int bl = u < 0x80 ? 1 : u < 0x800 ? 2 : u < 0x10000 ? 3 : 4;
        if (bl == 1) b[0] = (char)u;
        else if (bl == 2) { b[0] = (char)(0xC0 | (u >> 6)); b[1] = (char)(0x80 | (u & 63)); }
        else if (bl == 3) { b[0] = (char)(0xE0 | (u >> 12)); b[1] = (char)(0x80 | ((u >> 6) & 63)); b[2] = (char)(0x80 | (u & 63)); }
        else { b[0] = (char)(0xF0 | (u >> 18)); b[1] = (char)(0x80 | ((u >> 12) & 63)); b[2] = (char)(0x80 | ((u >> 6) & 63)); b[3] = (char)(0x80 | (u & 63)); }
        for (int i = 0; i < bl; ++i)
          if (o < n - 1) out[o++] = b[i];
        continue;
      }
      c = (unsigned char)(x == 'n' ? '\n' : x == 't' ? '\t' : x == 'r' ? '\r' : x == 'b' ? '\b' : x == 'f' ? '\f' : x);
    }
    if (o < n - 1) out[o++] = (char)c;
  }
  if (j->p < j->e) ++j->p;
  if (n > 0) out[o < n ? o : n - 1] = 0;
  /* une coupure au milieu d'un caractere UTF-8 : on retire le caractere entier */
  while (o > 0 && o >= n - 1 && ((unsigned char)out[o - 1] & 0xC0) == 0x80) out[--o] = 0;
  if (o > 0 && o >= n - 1 && ((unsigned char)out[o - 1] & 0xC0) == 0xC0) out[--o] = 0;
  return 1;
}
static int js_num(Js *j, long long *v) {
  js_ws(j);
  char *e;
  long long x = strtoll(j->p, &e, 10);
  if (e == j->p) return 0;
  j->p = e;
  if (j->p < j->e && *j->p == '.') /* nombre a virgule : partie entiere */
    while (j->p < j->e && ((*j->p >= '0' && *j->p <= '9') || *j->p == '.' || *j->p == 'e' || *j->p == 'E' || *j->p == '-' || *j->p == '+')) ++j->p;
  *v = x;
  return 1;
}
static int js_skip(Js *j) {
  js_ws(j);
  if (j->p >= j->e) return 0;
  char c = *j->p;
  if (c == '"') {
    char t[2];
    return js_str(j, t, 1);
  }
  if (c == '{' || c == '[') {
    char close = c == '{' ? '}' : ']';
    ++j->p;
    if (js_ch(j, close)) return 1;
    for (;;) {
      if (c == '{') {
        char t[2];
        if (!js_str(j, t, 1) || !js_ch(j, ':')) return 0;
      }
      if (!js_skip(j)) return 0;
      if (js_ch(j, ',')) continue;
      return js_ch(j, close);
    }
  }
  while (j->p < j->e && *j->p != ',' && *j->p != '}' && *j->p != ']') ++j->p; /* nombre, true, false, null */
  return 1;
}
/* [[chemin, taille], ...] -> fichiers du cote */
static int js_files(Js *j, XfSide *s, int cap) {
  if (!js_ch(j, '[')) return 0;
  if (js_ch(j, ']')) return 1;
  do {
    char rel[200];
    long long z = 0;
    if (!js_ch(j, '[') || !js_str(j, rel, sizeof(rel)) || !js_ch(j, ',') || !js_num(j, &z) || !js_ch(j, ']')) return 0;
    xf_add_file(s, cap, rel, z);
  } while (js_ch(j, ','));
  return js_ch(j, ']');
}
static int xf_parse_side(const char *buf, int len, XfSide *s) {
  Js j = {buf, buf + len};
  s->n = s->fn = s->accn = 0;
  s->free = -1;
  s->name[0] = s->plat[0] = 0;
  if (!js_ch(&j, '{')) return 0;
  if (js_ch(&j, '}')) return 1;
  do {
    char key[16];
    if (!js_str(&j, key, sizeof(key)) || !js_ch(&j, ':')) return 0;
    if (!strcmp(key, "name")) js_str(&j, s->name, sizeof(s->name));
    else if (!strcmp(key, "plat")) js_str(&j, s->plat, sizeof(s->plat));
    else if (!strcmp(key, "free")) js_num(&j, &s->free);
    else if (!strcmp(key, "acc")) {
      if (!js_ch(&j, '[')) return 0;
      if (!js_ch(&j, ']')) {
        do {
          char a[12];
          if (!js_str(&j, a, sizeof(a))) return 0;
          xf_add_acc(s, a);
        } while (js_ch(&j, ','));
        if (!js_ch(&j, ']')) return 0;
      }
    } else if (!strcmp(key, "games")) {
      if (!js_ch(&j, '[')) return 0;
      if (!js_ch(&j, ']')) {
        do {
          XfItem tmp, *it = s->n < XF_MAXI ? &s->it[s->n] : &tmp;
          memset(it, 0, sizeof(*it));
          it->f0 = s->fn;
          if (!js_ch(&j, '{')) return 0;
          if (!js_ch(&j, '}')) {
            do {
              char k2[8];
              long long v = 0;
              if (!js_str(&j, k2, sizeof(k2)) || !js_ch(&j, ':')) return 0;
              if (!strcmp(k2, "i")) js_str(&j, it->id, sizeof(it->id));
              else if (!strcmp(k2, "s")) js_str(&j, it->sys, sizeof(it->sys));
              else if (!strcmp(k2, "n")) js_str(&j, it->title, sizeof(it->title));
              else if (!strcmp(k2, "m")) js_str(&j, it->main, sizeof(it->main));
              else if (!strcmp(k2, "z")) { js_num(&j, &v); it->size = v; }
              else if (!strcmp(k2, "d")) { js_num(&j, &v); it->dir = v != 0; }
              else if (!strcmp(k2, "f")) { if (!js_files(&j, s, XF_MAXF)) return 0; }
              else if (!js_skip(&j)) return 0;
            } while (js_ch(&j, ','));
            if (!js_ch(&j, '}')) return 0;
          }
          it->fn = s->fn - it->f0;
          if (!it->main[0]) snprintf(it->main, sizeof(it->main), "%s", it->fn ? xf_base_name(s->f[it->f0].rel) : it->id);
          if (it != &tmp && it->id[0] && it->sys[0]) ++s->n;
        } while (js_ch(&j, ','));
        if (!js_ch(&j, ']')) return 0;
      }
    } else if (!js_skip(&j)) return 0;
  } while (js_ch(&j, ','));
  return 1;
}

/* ---- client HTTP (sockets) ---- */
static int xf_sock_to(const XfPeer *p) {
  int s = sceNetSocket("ap_xf_c", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM, 0);
  if (s < 0) return -1;
  int t = 15 * 1000 * 1000, big = 256 * 1024;
  sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &t, sizeof(t));
  sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_SNDTIMEO, &t, sizeof(t));
  sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVBUF, &big, sizeof(big));
  sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_SNDBUF, &big, sizeof(big));
  SceNetSockaddrIn a;
  memset(&a, 0, sizeof(a));
  a.sin_len = sizeof(a);
  a.sin_family = SCE_NET_AF_INET;
  a.sin_port = sceNetHtons((unsigned short)p->port);
  if (sceNetInetPton(SCE_NET_AF_INET, p->ip, &a.sin_addr) <= 0 || sceNetConnect(s, (SceNetSockaddr *)&a, sizeof(a)) < 0) {
    sceNetSocketClose(s);
    return -1;
  }
  return s;
}
static void xf_enc(const char *in, char *out, int n) { /* adresse : %XX hors lettres et chiffres */
  static const char hx[] = "0123456789ABCDEF";
  int o = 0;
  for (; *in && o < n - 4; ++in) {
    unsigned char c = (unsigned char)*in;
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') out[o++] = (char)c;
    else {
      out[o++] = '%';
      out[o++] = hx[c >> 4];
      out[o++] = hx[c & 15];
    }
  }
  out[o] = 0;
}
/* Envoie la requete (sans corps). -1 si pas de connexion. */
static int xf_req(const XfPeer *p, const char *method, const char *path, long long blen) {
  int s = xf_sock_to(p);
  if (s < 0) return -1;
  char h[700];
  int n = snprintf(h, sizeof(h), "%s %s HTTP/1.1\r\nHost: %s:%d\r\nConnection: close\r\n", method, path, p->ip, p->port);
  if (blen >= 0) n += snprintf(h + n, sizeof(h) - n, "Content-Length: %lld\r\nContent-Type: application/octet-stream\r\n", blen);
  n += snprintf(h + n, sizeof(h) - n, "\r\n");
  if (!tf_send(s, h, n)) {
    sceNetSocketClose(s);
    return -1;
  }
  return s;
}
/* Lit l'entete de la reponse dans xf_cbuf : code, taille (-1 inconnue), octets du corps deja lus (au debut de xf_cbuf). */
static int xf_resp(int s, long long *clen, int *pre) {
  int got = 0, hl = -1;
  char *b = (char *)xf_cbuf;
  *clen = -1;
  *pre = 0;
  while (got < 8191) {
    int r = sceNetRecv(s, b + got, 8191 - got, 0);
    if (r <= 0) return 0;
    got += r;
    b[got] = 0;
    char *e = strstr(b, "\r\n\r\n");
    if (e) {
      hl = (int)(e - b) + 4;
      break;
    }
  }
  if (hl < 0) return 0;
  int code = 0;
  sscanf(b, "HTTP/%*s %d", &code);
  for (char *p = b; p && p < b + hl; p = strstr(p, "\r\n")) {
    if (*p == '\r') p += 2;
    if (!strncasecmp(p, "Content-Length:", 15)) *clen = strtoll(p + 15, NULL, 10);
  }
  *pre = got - hl;
  if (*pre > 0) memmove(xf_cbuf, xf_cbuf + hl, *pre);
  return code;
}
/* Corps entier en memoire (malloc ; a liberer). */
static char *xf_body(int s, long long clen, int pre, int *len) {
  int cap = clen >= 0 ? (int)clen + 1 : 64 * 1024, n = pre;
  if (clen > 32 * 1024 * 1024) return NULL;
  char *b = malloc(cap < pre + 1 ? pre + 1 : cap);
  if (!b) return NULL;
  memcpy(b, xf_cbuf, pre);
  for (;;) {
    if (clen >= 0 && n >= clen) break;
    if (clen < 0 && n + 4096 > cap - 1) { /* taille inconnue : on agrandit (taille connue : tout tient deja) */
      char *nb = realloc(b, cap * 2);
      if (!nb) break;
      b = nb;
      cap *= 2;
    }
    int r = sceNetRecv(s, b + n, (unsigned)(cap - 1 - n), 0);
    if (r <= 0) break;
    n += r;
  }
  b[n] = 0;
  *len = n;
  return b;
}

/* ---- ecriture d'un fichier recu (dossier choisi selon le systeme) ---- */
/* Fichier d'un jeu PS1 en EBOOT ("Tekken 3/EBOOT.PBP", "Tekken 3/KEYS.BIN"...) : un seul dossier, fichiers du format. */
static int xf_ps1_eboot_dir(const char *rel) {
  const char *sl = strchr(rel, '/');
  if (!sl || strchr(sl + 1, '/')) return 0;
  const char *b = sl + 1;
  return !strcasecmp(b, "EBOOT.PBP") || !strcasecmp(b, "KEYS.BIN") || !strcasecmp(b, "DOCUMENT.DAT") || !strcasecmp(b, "LICENSE.RIF");
}
static int xf_dest(const char *sys, const char *rel, char *out, int n, char *err, int en) {
  if (!xf_rel_ok(rel)) {
    snprintf(err, en, "%s", L("Demande invalide"));
    return 0;
  }
  if (!strcmp(sys, "psp")) {
    sceIoMkdir("ux0:pspemu", 0777);
    if (ends_with_ci(rel, ".iso") || ends_with_ci(rel, ".cso")) snprintf(out, n, PSP_ISO_DIR "/%s", rel);
    else if (strchr(rel, '/')) snprintf(out, n, PSP_GAME_DIR "/%s", rel); /* jeu en EBOOT : son dossier dans PSP/GAME */
    else {
      snprintf(err, en, "%s", L("Fichier .iso ou .cso attendu"));
      return 0;
    }
    return 1;
  }
  if (!strcmp(sys, "vita")) {
    if (strlen(rel) < 11 || rel[9] != '/') {
      snprintf(err, en, "%s", L("Demande invalide"));
      return 0;
    }
    char app[40];
    snprintf(app, sizeof(app), "ux0:app/%.9s", rel);
    SceIoStat st;
    if (sceIoGetstat(app, &st) >= 0) {
      snprintf(err, en, "%s", L("Déjà installé : supprime-le d'abord pour le remplacer"));
      return 0;
    }
    sceIoMkdir("ux0:temp", 0777);
    snprintf(out, n, XF_TMP "/%s", rel);
    return 1;
  }
  int k = xf_slot_of_key(sys);
  if (k < 0 && !strcmp(sys, "ps1") && strchr(rel, '/') && xf_ps1_eboot_dir(rel)) { /* PS1 en EBOOT sans RetroArch : Adrenaline */
    sceIoMkdir("ux0:pspemu", 0777);
    snprintf(out, n, PSP_GAME_DIR "/%s", rel);
    return 1;
  }
  if (k < 0) {
    snprintf(err, en, "%s", L("Système non pris en charge ici"));
    return 0;
  }
  char dir[160];
  if (!rom_dir_of(k, dir, sizeof(dir), NULL)) {
    sceIoMkdir(ROMS_ROOT, 0777);
    snprintf(dir, sizeof(dir), ROMS_ROOT "/%s", slot_file[k]);
  }
  snprintf(out, n, "%s/%s", dir, rel);
  return 1;
}
/* Ecrit len octets venant de s (pre deja dans buf) dans dest ; prog : total ecrit. */
static int xf_write(int s, unsigned char *buf, const char *dest, long long len, int pre, long long base, volatile long long *prog, char *err, int en) {
  char part[300];
  snprintf(part, sizeof(part), "%s.part", dest);
  tf_mkdirs(dest);
  long long fr = tf_free_space(dest);
  if (fr >= 0 && fr < len + (1 << 20)) {
    snprintf(err, en, "%s", L("Pas assez de place sur la carte mémoire"));
    return 0;
  }
  SceUID o = sceIoOpen(part, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
  if (o < 0) {
    snprintf(err, en, L("Écriture impossible (%08X)"), (unsigned)o);
    return 0;
  }
  long long got = 0;
  int ok = 1;
  if (pre > 0) {
    if (pre > len) pre = (int)len;
    ok = sceIoWrite(o, buf, pre) == pre;
    got = pre;
  }
  if (prog) *prog = base + got;
  while (ok && got < len && !(xf_cancel && xf_job)) {
    long long want = len - got;
    int r = sceNetRecv(s, buf, want < XF_BUF ? (unsigned)want : XF_BUF, 0);
    if (r <= 0) break;
    if (sceIoWrite(o, buf, r) != r) {
      snprintf(err, en, "%s", L("Écriture impossible (carte pleine ?)"));
      ok = 0;
    }
    got += r;
    if (prog) *prog = base + got;
  }
  sceIoClose(o);
  if (ok && got < len) {
    if (!err[0]) snprintf(err, en, "%s", L("Transfert interrompu"));
    ok = 0;
  }
  if (!ok) {
    sceIoRemove(part);
    return 0;
  }
  sceIoRemove(dest);
  if (sceIoRename(part, dest) < 0) {
    sceIoRemove(part);
    snprintf(err, en, "%s", L("Écriture impossible"));
    return 0;
  }
  return 1;
}

/* Jeu Vita recu dans ux0:temp/apxf/<ID> : installe par l'installateur du systeme (comme un VPK). */
static int xf_promote(const char *id, char *err, int en) {
  char p[64], hb[96], l[120];
  snprintf(p, sizeof(p), XF_TMP "/%.9s", id);
  snprintf(hb, sizeof(hb), "%s/sce_sys/package/head.bin", p);
  if (!file_exists(hb)) {
    snprintf(err, en, "%s", L("Jeu Vita incomplet (sce_sys/package/head.bin manquant)"));
    tool_rmtree(p);
    return 0;
  }
  int r = promoter_load(), st = 1, res = -1, inited = 0;
  if (r >= 0) {
    r = scePromoterUtilityInit();
    inited = r >= 0;
  }
  if (r >= 0) r = scePromoterUtilityPromotePkgWithRif(p, 1);
  for (int k = 0; r >= 0 && k < 1800; ++k) { /* 3 min au plus */
    int g = scePromoterUtilityGetState(&st);
    if (g < 0 || st == 0) break;
    sceKernelDelayThread(100 * 1000);
  }
  if (r >= 0) {
    r = scePromoterUtilityGetResult(&res);
    if (r >= 0) r = res;
  }
  if (inited) scePromoterUtilityExit();
  tool_rmtree(p);
  snprintf(l, sizeof(l), "transfert de jeux : installation de %s %08X", id, (unsigned)r);
  log_line(l);
  if (r < 0) snprintf(err, en, L("Installation impossible (%08X)"), (unsigned)r);
  else xf_need_rescan = 1;
  return r >= 0;
}

/* ---- serveur HTTP ---- */
static void xf_json_files(int s, const XfSide *side, const XfItem *it) {
  char num[40];
  tf_jraw(s, "[");
  for (int j = 0; j < it->fn; ++j) {
    tf_jraw(s, j ? ",[" : "[");
    tf_jstr(s, side->f[it->f0 + j].rel);
    snprintf(num, sizeof(num), ",%lld]", side->f[it->f0 + j].size);
    tf_jraw(s, num);
  }
  tf_jraw(s, "]");
}
static void xf_srv_list(int s) {
  static const char h[] = "HTTP/1.1 200 OK\r\nContent-Type: application/json; charset=utf-8\r\nConnection: close\r\n\r\n";
  char num[64];
  while (!xf_mine_ready && xf_run) sceKernelDelayThread(100 * 1000);
  const XfSide *m = &xf_mine;
  tf_send(s, h, (int)sizeof(h) - 1);
  tf_jlen = 0;
  tf_jraw(s, "{\"ap\":1,\"name\":");
  tf_jstr(s, m->name);
  snprintf(num, sizeof(num), ",\"plat\":\"vita\",\"free\":%lld,\"acc\":[", m->free);
  tf_jraw(s, num);
  for (int i = 0; i < m->accn; ++i) {
    if (i) tf_jraw(s, ",");
    tf_jstr(s, m->acc[i]);
  }
  tf_jraw(s, "],\"games\":[");
  for (int i = 0; i < m->n; ++i) {
    const XfItem *it = &m->it[i];
    tf_jraw(s, i ? ",{\"i\":" : "{\"i\":");
    tf_jstr(s, it->id);
    tf_jraw(s, ",\"s\":");
    tf_jstr(s, it->sys);
    tf_jraw(s, ",\"n\":");
    tf_jstr(s, it->title);
    tf_jraw(s, ",\"m\":");
    tf_jstr(s, it->main);
    snprintf(num, sizeof(num), ",\"z\":%lld", it->size);
    tf_jraw(s, num);
    if (it->dir) tf_jraw(s, ",\"d\":1}");
    else {
      tf_jraw(s, ",\"f\":");
      xf_json_files(s, m, it);
      tf_jraw(s, "}");
    }
  }
  tf_jraw(s, "]}");
  tf_jflush(s);
}
static void xf_srv_files(int s, const char *id) {
  static const char h[] = "HTTP/1.1 200 OK\r\nContent-Type: application/json; charset=utf-8\r\nConnection: close\r\n\r\n";
  XfItem *it = xf_find(&xf_mine, id);
  if (!it) {
    tf_reply(s, 404, "text/plain", "404", -1);
    return;
  }
  static XfSide tmp;
  if (!xf_ftmp) xf_ftmp = malloc(sizeof(XfFile) * XF_JOBF);
  if (!xf_ftmp) {
    tf_reply(s, 500, "text/plain", "memoire", -1);
    return;
  }
  tmp.f = xf_ftmp;
  tmp.fn = 0;
  if (it->dir) xf_walk(&tmp, XF_JOBF, it->base, it->id, 12);
  else
    for (int j = 0; j < it->fn; ++j) xf_add_file(&tmp, XF_JOBF, xf_mine.f[it->f0 + j].rel, xf_mine.f[it->f0 + j].size);
  XfItem one = *it;
  one.f0 = 0;
  one.fn = tmp.fn;
  tf_send(s, h, (int)sizeof(h) - 1);
  tf_jlen = 0;
  tf_jraw(s, "{\"f\":");
  xf_json_files(s, &tmp, &one);
  tf_jraw(s, "}");
  tf_jflush(s);
}
/* Chemin du fichier sur la carte : un jeu en EBOOT est annonce sous le nom du jeu, son dossier reel est rdir. */
static void xf_real_path(const XfItem *it, const char *rel, char *p, int n) {
  size_t vl = it->vdir[0] ? strlen(it->vdir) : 0;
  if (vl && !strncmp(rel, it->vdir, vl) && rel[vl] == '/') snprintf(p, n, "%s/%s%s", it->base, it->rdir, rel + vl);
  else snprintf(p, n, "%s/%s", it->base, rel);
}
static void xf_srv_get(int s, const char *id, const char *rel) {
  XfItem *it = xf_find(&xf_mine, id);
  int ok = it && xf_rel_ok(rel);
  if (ok && it->dir) ok = !strncmp(rel, it->id, strlen(it->id)) && rel[strlen(it->id)] == '/';
  else if (ok) {
    ok = 0;
    for (int j = 0; j < it->fn; ++j)
      if (!strcmp(xf_mine.f[it->f0 + j].rel, rel)) ok = 1;
  }
  char p[300];
  if (ok) xf_real_path(it, rel, p, sizeof(p));
  SceUID f = ok ? sceIoOpen(p, SCE_O_RDONLY, 0) : -1;
  if (f < 0) {
    tf_reply(s, 404, "text/plain", "404", -1);
    return;
  }
  long long len = sceIoLseek(f, 0, SCE_SEEK_END);
  sceIoLseek(f, 0, SCE_SEEK_SET);
  if (strcmp(xf_tx_id, id)) { /* nouveau jeu demande : la fenetre d'envoi le suit */
    snprintf(xf_tx_id, sizeof(xf_tx_id), "%s", id);
    snprintf(xf_tx_name, sizeof(xf_tx_name), "%s", it->title);
    xf_tx_tot = it->size > 0 ? it->size : len;
    xf_tx_got = 0;
    xf_tx_t0 = sceKernelGetProcessTimeWide();
  }
  xf_tx_last = sceKernelGetProcessTimeWide();
  char h[200];
  int n = snprintf(h, sizeof(h), "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: %lld\r\nConnection: close\r\n\r\n", len);
  if (tf_send(s, h, n)) {
    long long sent = 0;
    while (sent < len && xf_run) {
      int r = sceIoRead(f, xf_sbuf, XF_BUF);
      if (r <= 0 || !tf_send(s, xf_sbuf, r)) break;
      sent += r;
      xf_tx_got += r;
      xf_tx_last = sceKernelGetProcessTimeWide();
    }
  }
  sceIoClose(f);
}
static void xf_handle(int s) {
  int t = 6 * 1000 * 1000;
  sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &t, sizeof(t));
  int got = 0, hl = -1;
  char *b = (char *)xf_sbuf;
  while (got < 8191) {
    int r = sceNetRecv(s, b + got, 8191 - got, 0);
    if (r <= 0) return;
    got += r;
    b[got] = 0;
    char *e = strstr(b, "\r\n\r\n");
    if (e) {
      hl = (int)(e - b) + 4;
      break;
    }
  }
  if (hl < 0) return;
  char method[8] = "", target[700] = "";
  sscanf(b, "%7s %699s", method, target);
  long long clen = 0;
  for (char *p = b; p && p < b + hl; p = strstr(p, "\r\n")) {
    if (*p == '\r') p += 2;
    if (!strncasecmp(p, "Content-Length:", 15)) clen = strtoll(p + 15, NULL, 10);
  }
  int pre = got - hl;
  if (pre > 0) memmove(xf_sbuf, xf_sbuf + hl, pre);
  char *q = strchr(target, '?');
  if (q) *q++ = 0;
  char id[200], rel[200], sys[16];
  tf_param(q, "i", id, sizeof(id));
  tf_param(q, "p", rel, sizeof(rel));
  tf_param(q, "s", sys, sizeof(sys));
  if (!strcmp(method, "GET") && !strcmp(target, "/xf/list")) xf_srv_list(s);
  else if (!strcmp(method, "GET") && !strcmp(target, "/xf/files")) xf_srv_files(s, id);
  else if (!strcmp(method, "GET") && !strcmp(target, "/xf/get")) xf_srv_get(s, id, rel);
  else if (!strcmp(method, "POST") && !strcmp(target, "/xf/put")) {
    char dest[300], err[120] = "";
    int ok = 0;
    t = 30 * 1000 * 1000;
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &t, sizeof(t));
    if (xf_dest(sys, rel, dest, sizeof(dest), err, sizeof(err))) {
      const char *sl = strchr(rel, '/'); /* nom du jeu : son dossier, sinon son fichier */
      if (sl) snprintf(xf_rx_name, sizeof(xf_rx_name), "%.*s", (int)(sl - rel), rel);
      else snprintf(xf_rx_name, sizeof(xf_rx_name), "%s", rel);
      if (strcmp(xf_rx_game, xf_rx_name) || !xf_remote_busy()) { /* nouveau jeu */
        snprintf(xf_rx_game, sizeof(xf_rx_game), "%s", xf_rx_name);
        xf_rx_sum = 0;
        xf_rx_t0 = sceKernelGetProcessTimeWide();
        char tt[24];
        tf_param(q, "t", tt, sizeof(tt)); /* taille du jeu entier (envoyeurs 1.3) */
        xf_rx_gtot = tt[0] ? strtoll(tt, NULL, 10) : -1;
      }
      xf_rx_tot = clen;
      xf_rx_got = 0;
      xf_rx_busy = 1;
      ok = xf_write(s, xf_sbuf, dest, clen, pre, 0, &xf_rx_got, err, sizeof(err));
      xf_rx_sum += xf_rx_got;
      xf_rx_busy = 0;
      xf_rx_last = sceKernelGetProcessTimeWide();
      if (ok && strcmp(sys, "vita")) xf_need_rescan = 1;
      char l[200];
      snprintf(l, sizeof(l), "transfert de jeux : recu %s/%s %s", sys, rel, ok ? "ok" : err);
      log_line(l);
    }
    tf_reply_json(s, ok, err);
  } else if (!strcmp(method, "POST") && !strcmp(target, "/xf/bye")) { /* l'autre a quitte : on quitte aussi */
    xf_peer_left = 1;
    tf_reply_json(s, 1, "");
  } else if (!strcmp(method, "POST") && !strcmp(target, "/xf/done")) {
    char err[120] = "";
    int ok = !strcmp(sys, "vita") && strlen(id) == 9 && xf_rel_ok(id) ? xf_promote(id, err, sizeof(err)) : 1;
    tf_reply_json(s, ok, err);
  } else {
    tf_reply(s, 404, "text/plain", "404", -1);
  }
}
static int xf_srv_thread(SceSize a, void *p) {
  (void)a;
  (void)p;
  while (xf_run) {
    SceNetSockaddrIn ad;
    unsigned int al = sizeof(ad);
    int c = sceNetAccept(xf_ls, (SceNetSockaddr *)&ad, &al);
    if (c < 0) {
      if (!xf_run) break;
      sceKernelDelayThread(100 * 1000);
      continue;
    }
    int big = 256 * 1024;
    sceNetSetsockopt(c, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVBUF, &big, sizeof(big));
    sceNetSetsockopt(c, SCE_NET_SOL_SOCKET, SCE_NET_SO_SNDBUF, &big, sizeof(big));
    xf_handle(c);
    sceNetSocketClose(c);
  }
  sceKernelExitDeleteThread(0);
  return 0;
}

/* ---- recherche des appareils (UDP) ---- */
static void xf_card(char *out, int n) {
  snprintf(out, n, "{\"ap\":1,\"name\":\"%s\",\"plat\":\"vita\",\"port\":%d}", xf_mine.name[0] ? xf_mine.name : "PS Vita", XF_HTTP_PORT);
}
static void xf_peer_add(const char *ip, const char *json, int len) {
  Js j = {json, json + len};
  XfPeer p;
  memset(&p, 0, sizeof(p));
  long long ap = 0, port = XF_HTTP_PORT;
  if (!js_ch(&j, '{')) return;
  do {
    char k[12];
    if (!js_str(&j, k, sizeof(k)) || !js_ch(&j, ':')) return;
    if (!strcmp(k, "name")) js_str(&j, p.name, sizeof(p.name));
    else if (!strcmp(k, "plat")) js_str(&j, p.plat, sizeof(p.plat));
    else if (!strcmp(k, "port")) js_num(&j, &port);
    else if (!strcmp(k, "ap")) js_num(&j, &ap);
    else if (!js_skip(&j)) return;
  } while (js_ch(&j, ','));
  if (ap != 1) return;
  snprintf(p.ip, sizeof(p.ip), "%s", ip);
  p.port = (int)port;
  if (!p.name[0]) snprintf(p.name, sizeof(p.name), "%s", ip);
  for (int i = 0; i < xf_npeers; ++i)
    if (!strcmp(xf_peers[i].ip, ip)) return;
  if (xf_npeers < XF_MAXP) {
    xf_peers[xf_npeers] = p;
    __sync_synchronize();
    ++xf_npeers;
  }
}
static int xf_disc_thread(SceSize a, void *pp) {
  (void)a;
  (void)pp;
  int u = xf_us;
  char buf[1500], card[200], q[220];
  unsigned long long last = 0;
  while (xf_run) {
    unsigned long long now = sceKernelGetProcessTimeWide();
    if (xf_step == 0 && now - last > 2000000ULL) {
      last = now;
      xf_card(card, sizeof(card));
      int n = snprintf(q, sizeof(q), "APXF?%s", card);
      SceNetSockaddrIn to;
      memset(&to, 0, sizeof(to));
      to.sin_len = sizeof(to);
      to.sin_family = SCE_NET_AF_INET;
      to.sin_port = sceNetHtons(XF_DISC_PORT);
      to.sin_addr.s_addr = 0xFFFFFFFFu;
      sceNetSendto(u, q, (unsigned)n, 0, (SceNetSockaddr *)&to, sizeof(to));
    }
    SceNetSockaddrIn from;
    unsigned int fl = sizeof(from);
    int r = sceNetRecvfrom(u, buf, sizeof(buf) - 1, 0, (SceNetSockaddr *)&from, &fl);
    if (r <= 0) continue;
    buf[r] = 0;
    char ip[20];
    sceNetInetNtop(SCE_NET_AF_INET, &from.sin_addr, ip, sizeof(ip));
    if (!strcmp(ip, xf_myip)) continue;
    const char *js = buf;
    if (!strncmp(buf, "APXF?", 5)) {
      xf_card(card, sizeof(card));
      sceNetSendto(u, card, (unsigned)strlen(card), 0, (SceNetSockaddr *)&from, fl);
      js = buf + 5;
    }
    if (*js == '{') xf_peer_add(ip, js, (int)strlen(js));
  }
  sceKernelExitDeleteThread(0);
  return 0;
}

/* ---- connexion : liste de l'autre appareil ---- */
static int xf_conn_thread(SceSize a, void *p) {
  (void)a;
  (void)p;
  long long clen;
  int pre, len = 0;
  int s = xf_req(&xf_peer, "GET", "/xf/list", -1);
  int code = s >= 0 ? xf_resp(s, &clen, &pre) : 0;
  char *b = code == 200 ? xf_body(s, clen, pre, &len) : NULL;
  if (s >= 0) sceNetSocketClose(s);
  int ok = b && xf_parse_side(b, len, &xf_next);
  free(b);
  if (ok) {
    if (!xf_next.name[0]) snprintf(xf_next.name, sizeof(xf_next.name), "%s", xf_peer.name);
    __sync_synchronize();
    xf_next_ready = 1;
  } else {
    snprintf(xf_err, sizeof(xf_err), L("Pas de réponse de %s"), xf_peer.ip);
  }
  char l[120];
  snprintf(l, sizeof(l), "transfert de jeux : liste de %s %s (%d jeux)", xf_peer.ip, ok ? "ok" : "ECHEC", xf_next.n);
  log_line(l);
  xf_loading = 0;
  sceKernelExitDeleteThread(0);
  return 0;
}
static void xf_connect(const XfPeer *p) {
  xf_peer = *p;
  xf_peer_left = 0;
  xf_err[0] = 0;
  xf_next_ready = 0;
  xf_loading = 1;
  SceUID th = sceKernelCreateThread("ap_xf_conn", xf_conn_thread, 0x10000100, 0x10000, 0, 0, NULL);
  if (th < 0 || sceKernelStartThread(th, 0, NULL) < 0) xf_conn_thread(0, NULL);
}
static void xf_connect_addr(const char *t) {
  XfPeer p;
  memset(&p, 0, sizeof(p));
  snprintf(p.ip, sizeof(p.ip), "%.19s", t);
  char *c = strchr(p.ip, ':');
  p.port = XF_HTTP_PORT;
  if (c) {
    *c = 0;
    p.port = atoi(c + 1);
  }
  snprintf(p.name, sizeof(p.name), "%s", p.ip);
  if (p.ip[0]) xf_connect(&p);
}

/* ---- transfert ---- */
static XfSide xf_jtmp; /* fichiers du jeu en cours */
static int xf_job_files(int send, const XfItem *it) {
  xf_jtmp.fn = 0;
  if (!xf_jtmp.f) xf_jtmp.f = malloc(sizeof(XfFile) * XF_JOBF);
  if (!xf_jtmp.f) return 0;
  XfSide *src = send ? &xf_mine : &xf_theirs;
  if (!it->dir) {
    for (int j = 0; j < it->fn; ++j) xf_add_file(&xf_jtmp, XF_JOBF, src->f[it->f0 + j].rel, src->f[it->f0 + j].size);
    return 1;
  }
  if (send) {
    xf_walk(&xf_jtmp, XF_JOBF, it->base, it->id, 12);
    return xf_jtmp.fn > 0;
  }
  char path[300], e[220];
  xf_enc(it->id, e, sizeof(e));
  snprintf(path, sizeof(path), "/xf/files?i=%s", e);
  long long clen;
  int pre, len = 0;
  int s = xf_req(&xf_peer, "GET", path, -1);
  int code = s >= 0 ? xf_resp(s, &clen, &pre) : 0;
  char *b = code == 200 ? xf_body(s, clen, pre, &len) : NULL;
  if (s >= 0) sceNetSocketClose(s);
  int ok = 0;
  if (b) {
    Js j = {b, b + len};
    char k[4];
    ok = js_ch(&j, '{') && js_str(&j, k, sizeof(k)) && js_ch(&j, ':') && js_files(&j, &xf_jtmp, XF_JOBF);
  }
  free(b);
  return ok;
}
static int xf_job_thread(SceSize a, void *p) {
  (void)a;
  (void)p;
  int send = xf_job_send;
  XfSide *src = send ? &xf_mine : &xf_theirs;
  char path[700], e1[220], e2[260], err[120] = "";
  for (int n = 0; n < xf_job_n && !xf_cancel && !err[0]; ++n) {
    XfItem *it = &src->it[xf_job_items[n]];
    snprintf(xf_cur, sizeof(xf_cur), "%s", it->title);
    if (!xf_job_files(send, it)) {
      snprintf(err, sizeof(err), "%s", L("Liste des fichiers impossible"));
      break;
    }
    for (int f = 0; f < xf_jtmp.fn && !xf_cancel && !err[0]; ++f) {
      const XfFile *fl = &xf_jtmp.f[f];
      long long base = xf_all_got;
      if (send) {
        char lp[300];
        xf_real_path(it, fl->rel, lp, sizeof(lp));
        SceUID in = sceIoOpen(lp, SCE_O_RDONLY, 0);
        if (in < 0) {
          snprintf(err, sizeof(err), L("Lecture impossible : %s"), xf_base_name(fl->rel));
          break;
        }
        long long len = sceIoLseek(in, 0, SCE_SEEK_END);
        sceIoLseek(in, 0, SCE_SEEK_SET);
        xf_enc(it->sys, e1, sizeof(e1));
        xf_enc(fl->rel, e2, sizeof(e2));
        snprintf(path, sizeof(path), "/xf/put?s=%s&p=%s&z=%lld&t=%lld", e1, e2, len, it->size);
        int s = xf_req(&xf_peer, "POST", path, len);
        long long sent = 0;
        while (s >= 0 && sent < len && !xf_cancel) {
          int r = sceIoRead(in, xf_cbuf, XF_BUF);
          if (r <= 0 || !tf_send(s, xf_cbuf, r)) break;
          sent += r;
          xf_all_got = base + sent;
        }
        sceIoClose(in);
        long long clen;
        int pre, blen = 0;
        int code = s >= 0 && sent == len ? xf_resp(s, &clen, &pre) : 0;
        char *b = code ? xf_body(s, clen, pre, &blen) : NULL;
        if (s >= 0) sceNetSocketClose(s);
        if (xf_cancel) break;
        if (!b || !strstr(b, "\"ok\":true")) {
          const char *m = b ? strstr(b, "\"err\":\"") : NULL;
          if (m) {
            Js j = {m + 6, b + blen};
            js_str(&j, err, sizeof(err));
          }
          if (!err[0]) snprintf(err, sizeof(err), "%s", s < 0 ? L("Connexion perdue") : L("Refusé par l'autre appareil"));
        }
        free(b);
      } else {
        char dest[300];
        if (!xf_dest(it->sys, fl->rel, dest, sizeof(dest), err, sizeof(err))) break;
        xf_enc(it->id, e1, sizeof(e1));
        xf_enc(fl->rel, e2, sizeof(e2));
        snprintf(path, sizeof(path), "/xf/get?i=%s&p=%s", e1, e2);
        int s = xf_req(&xf_peer, "GET", path, -1);
        long long clen;
        int pre;
        int code = s >= 0 ? xf_resp(s, &clen, &pre) : 0;
        if (code != 200) snprintf(err, sizeof(err), "%s", s < 0 ? L("Connexion perdue") : L("Fichier introuvable sur l'autre appareil"));
        else {
          int ok = xf_write(s, xf_cbuf, dest, clen >= 0 ? clen : fl->size, pre, base, &xf_all_got, err, sizeof(err));
          if (!ok && !err[0]) snprintf(err, sizeof(err), "%s", L("Transfert interrompu"));
          if (ok && strcmp(it->sys, "vita")) xf_need_rescan = 1;
        }
        if (s >= 0) sceNetSocketClose(s);
      }
      xf_all_got = base + fl->size;
    }
    if (!err[0] && !xf_cancel && !strcmp(it->sys, "vita")) { /* jeu Vita : installe une fois tous les fichiers la */
      if (send) {
        xf_enc(it->id, e1, sizeof(e1));
        snprintf(path, sizeof(path), "/xf/done?s=vita&i=%s", e1);
        int s = xf_req(&xf_peer, "POST", path, 0);
        long long clen;
        int pre, blen = 0;
        int code = s >= 0 ? xf_resp(s, &clen, &pre) : 0;
        char *b = code ? xf_body(s, clen, pre, &blen) : NULL;
        if (s >= 0) sceNetSocketClose(s);
        if (!b || !strstr(b, "\"ok\":true")) snprintf(err, sizeof(err), "%s", L("Installation impossible sur l'autre appareil"));
        free(b);
      } else {
        xf_promote(it->id, err, sizeof(err));
      }
    }
    if (!err[0] && !xf_cancel) ++xf_done_n;
  }
  snprintf(xf_job_err, sizeof(xf_job_err), "%s", err);
  char l[200];
  snprintf(l, sizeof(l), "transfert de jeux : %s %d / %d %s", send ? "envoi" : "reception", xf_done_n, xf_job_n, err);
  log_line(l);
  __sync_synchronize();
  xf_job_end = 1;
  sceKernelExitDeleteThread(0);
  return 0;
}

/* ---- ouverture / fermeture ---- */
static void xf_stop_server(void) {
  if (!xf_run) return;
  xf_run = 0;
  for (int i = 0; i < 50 && (!xf_mine_ready || xf_loading); ++i) sceKernelDelayThread(20 * 1000); /* liste en preparation */
  if (xf_ls >= 0) sceNetSocketAbort(xf_ls, 0);
  if (xf_us >= 0) sceNetSocketAbort(xf_us, 0);
  SceUInt tmo = 3 * 1000 * 1000;
  if (xf_srv_th >= 0) sceKernelWaitThreadEnd(xf_srv_th, NULL, &tmo);
  tmo = 3 * 1000 * 1000;
  if (xf_disc_th >= 0) sceKernelWaitThreadEnd(xf_disc_th, NULL, &tmo);
  xf_srv_th = xf_disc_th = -1;
  if (xf_ls >= 0) sceNetSocketClose(xf_ls);
  if (xf_us >= 0) sceNetSocketClose(xf_us);
  xf_ls = xf_us = -1;
  if (!xf_mine_ready || xf_loading) return; /* un fil s'en sert encore : gardee pour la prochaine ouverture */
  /* memoire rendue (ecran ferme, plus de transfert) */
  XfSide *sd[3] = {&xf_mine, &xf_theirs, &xf_next};
  for (int i = 0; i < 3; ++i) {
    free(sd[i]->it);
    free(sd[i]->f);
    sd[i]->it = NULL;
    sd[i]->f = NULL;
    sd[i]->n = sd[i]->fn = 0;
  }
  free(xf_jtmp.f);
  free(xf_ftmp);
  free(xf_sbuf);
  free(xf_cbuf);
  xf_jtmp.f = NULL;
  xf_ftmp = NULL;
  xf_sbuf = xf_cbuf = NULL;
}
static int xf_alloc(void) {
  if (!xf_sbuf) xf_sbuf = malloc(XF_BUF + 16);
  if (!xf_cbuf) xf_cbuf = malloc(XF_BUF + 16);
  if (!xf_mine.it) xf_mine.it = malloc(sizeof(XfItem) * XF_MAXI);
  if (!xf_mine.f) xf_mine.f = malloc(sizeof(XfFile) * XF_MAXF);
  if (!xf_theirs.it) xf_theirs.it = malloc(sizeof(XfItem) * XF_MAXI);
  if (!xf_theirs.f) xf_theirs.f = malloc(sizeof(XfFile) * XF_MAXF);
  if (!xf_next.it) xf_next.it = malloc(sizeof(XfItem) * XF_MAXI);
  if (!xf_next.f) xf_next.f = malloc(sizeof(XfFile) * XF_MAXF);
  return xf_sbuf && xf_cbuf && xf_mine.it && xf_mine.f && xf_theirs.it && xf_theirs.f && xf_next.it && xf_next.f;
}
static void xf_start(void) {
  xf_open = 1;
  xf_peer_left = 0;
  if (xf_job && xf_bg) { /* transfert en arriere-plan : on y revient */
    xf_bg = 0;
    xf_step = 4;
    return;
  }
  xf_step = 0;
  xf_err[0] = 0;
  xf_npeers = 0;
  xf_psel = 0;
  xf_loading = 0;
  xf_theirs_ready = 0;
  xf_mine_ready = 0;
  xf_need_rescan = 0;
  net_ip_text(xf_myip, sizeof(xf_myip));
  if (!strcmp(xf_myip, "-")) {
    snprintf(xf_err, sizeof(xf_err), "%s", L("Pas de Wi-Fi : connecte la console à ton réseau."));
    return;
  }
  if (!xf_alloc()) {
    snprintf(xf_err, sizeof(xf_err), "%s", L("Mémoire insuffisante"));
    return;
  }
  SceUID th = sceKernelCreateThread("ap_xf_liste", xf_scan_thread, 0x10000100, 0x10000, 0, 0, NULL);
  if (th < 0 || sceKernelStartThread(th, 0, NULL) < 0) xf_scan_thread(0, NULL);
  /* serveur HTTP */
  int s = sceNetSocket("ap_xf", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM, 0), one = 1, r = s;
  SceNetSockaddrIn a;
  memset(&a, 0, sizeof(a));
  a.sin_len = sizeof(a);
  a.sin_family = SCE_NET_AF_INET;
  a.sin_port = sceNetHtons(XF_HTTP_PORT);
  a.sin_addr.s_addr = SCE_NET_INADDR_ANY;
  if (s >= 0) {
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_REUSEADDR, &one, sizeof(one));
    r = sceNetBind(s, (SceNetSockaddr *)&a, sizeof(a));
    if (r >= 0) r = sceNetListen(s, 4);
  }
  if (r < 0) {
    if (s >= 0) sceNetSocketClose(s);
    snprintf(xf_err, sizeof(xf_err), L("Serveur impossible (%08X)"), (unsigned)r);
    return;
  }
  xf_ls = s;
  /* recherche */
  int u = sceNetSocket("ap_xf_udp", SCE_NET_AF_INET, SCE_NET_SOCK_DGRAM, 0);
  if (u >= 0) {
    int t = 500 * 1000;
    sceNetSetsockopt(u, SCE_NET_SOL_SOCKET, SCE_NET_SO_REUSEADDR, &one, sizeof(one));
    sceNetSetsockopt(u, SCE_NET_SOL_SOCKET, SCE_NET_SO_BROADCAST, &one, sizeof(one));
    sceNetSetsockopt(u, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &t, sizeof(t));
    a.sin_port = sceNetHtons(XF_DISC_PORT);
    if (sceNetBind(u, (SceNetSockaddr *)&a, sizeof(a)) < 0) {
      sceNetSocketClose(u);
      u = -1;
    }
  }
  xf_us = u;
  xf_run = 1;
  xf_srv_th = sceKernelCreateThread("ap_xf_srv", xf_srv_thread, 0x10000100, 0x10000, 0, 0, NULL);
  if (xf_srv_th >= 0 && sceKernelStartThread(xf_srv_th, 0, NULL) < 0) xf_srv_th = -1;
  if (u >= 0) {
    xf_disc_th = sceKernelCreateThread("ap_xf_disc", xf_disc_thread, 0x10000100, 0x4000, 0, 0, NULL);
    if (xf_disc_th >= 0 && sceKernelStartThread(xf_disc_th, 0, NULL) < 0) xf_disc_th = -1;
  }
  log_line("transfert de jeux : ouvert (HTTP 7713, recherche UDP 7712)");
}
static int xf_there(int c, const XfItem *it);
/* Jeu recu : ajoute a la liste d'ici (sans base : pas renvoyable avant le scan), pour "Deja la-bas". */
static void xf_mark_got(const XfItem *it) {
  XfSide *m = &xf_mine;
  if (m->n >= XF_MAXI || xf_there(1, it)) return;
  XfItem *d = &m->it[m->n];
  *d = *it;
  d->base[0] = d->rdir[0] = d->vdir[0] = 0;
  d->f0 = m->fn;
  d->fn = 0;
  __sync_synchronize();
  ++m->n;
}
/* On quitte : l'autre appareil ferme aussi son ecran (sinon il reste sur des listes mortes). */
static void xf_bye(void) {
  if (xf_peer_left) return; /* il est deja parti */
  if (!xf_theirs_ready || !xf_peer.ip[0]) return;
  int s = xf_req(&xf_peer, "POST", "/xf/bye", 0);
  if (s >= 0) sceNetSocketClose(s);
}
static void xf_close(void) {
  if (xf_job) { /* le transfert continue */
    xf_open = 0;
    xf_bg = 1;
    return;
  }
  if (xf_need_rescan && xf_step != 5) { /* jeux recus : on demande avant de scanner (ca peut etre long) */
    xf_step = 5;
    return;
  }
  xf_open = 0;
  xf_bye();
  xf_stop_server();
  xf_need_rescan = 0;
}

/* Fil principal, a chaque image : fin d'un transfert, veille. */
static void xf_poll(void) {
  if (xf_open || xf_job) sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT); /* pas de veille : le Wi-Fi reste actif */
  if (xf_peer_left && xf_open && !xf_job && xf_step <= 3 && !xf_remote_busy()) { /* l'autre a quitte : on quitte aussi */
    snprintf(toast_text, sizeof(toast_text), "%s", L("L'autre appareil a quitté le transfert"));
    toast_time = 3.0f;
    xf_close();
  }
  if (!xf_job_end) return;
  xf_job_end = 0;
  xf_job = 0;
  int n = xf_done_n;
  if (xf_cancel) snprintf(toast_text, sizeof(toast_text), "%s", L("Transfert arrêté"));
  else if (xf_job_err[0]) snprintf(toast_text, sizeof(toast_text), "%s", xf_job_err);
  else if (xf_job_send) snprintf(toast_text, sizeof(toast_text), L(n > 1 ? "%d jeux envoyés" : "%d jeu envoyé"), n);
  else snprintf(toast_text, sizeof(toast_text), L(n > 1 ? "%d jeux reçus" : "%d jeu reçu"), n);
  toast_time = 3.0f;
  memset(xf_chk, 0, sizeof(xf_chk));
  if (xf_bg) { /* fini en arriere-plan : pas de scan d'office, il se fait depuis les Reglages */
    xf_bg = 0;
    xf_bye();
    xf_stop_server();
    if (xf_need_rescan && n > 0) {
      snprintf(toast_text, sizeof(toast_text), "%s", L("Jeux reçus : Réglages › Scanner la bibliothèque pour les voir"));
      toast_time = 4.0f;
    }
    xf_need_rescan = 0;
    return;
  }
  if (!xf_job_send && n > 0) /* jeux recus : comptes comme presents ici (le scan se fait en quittant, si on veut) */
    for (int i = 0; i < xf_job_n; ++i) xf_mark_got(&xf_theirs.it[xf_job_items[i]]);
  xf_step = 1;
  xf_connect(&xf_peer); /* liste de l'autre a jour */
}

/* ---- listes ---- */
static void xf_build_sys(void) {
  xf_nsys = 0;
  for (int c = 0; c < 2; ++c) {
    XfSide *s = c ? &xf_theirs : &xf_mine;
    for (int i = 0; i < s->n; ++i) {
      int f = 0;
      for (int k = 0; k < xf_nsys; ++k)
        if (!strcmp(xf_sys[k], s->it[i].sys)) f = 1;
      if (!f && xf_nsys < 40) snprintf(xf_sys[xf_nsys++], 12, "%s", s->it[i].sys);
    }
  }
}
static int xf_view(int c, int *out) {
  XfSide *s = c ? &xf_theirs : &xf_mine;
  if (!c && !xf_mine_ready) return 0; /* liste de cette console en preparation */
  const char *f = xf_sysf > 0 && xf_sysf <= xf_nsys ? xf_sys[xf_sysf - 1] : NULL;
  int n = 0;
  for (int i = 0; i < s->n; ++i)
    if (!f || !strcmp(s->it[i].sys, f)) out[n++] = i;
  return n;
}
static int xf_accepts(const XfSide *s, const char *k) {
  for (int i = 0; i < s->accn; ++i)
    if (!strcmp(s->acc[i], k)) return 1;
  return 0;
}
/* Raison pour laquelle le jeu ne peut pas aller de l'autre cote ("" = possible). */
static const char *xf_why(int c, const XfItem *it) {
  static char w[120];
  const XfSide *dst = c ? &xf_mine : &xf_theirs;
  if (!c && !it->base[0]) return L("Reçu à l'instant : scanne la bibliothèque pour pouvoir l'envoyer");
  if (xf_accepts(dst, it->sys)) return "";
  if (!strcmp(it->sys, "vita")) return L("Jeu Vita : seulement vers une autre Vita");
  snprintf(w, sizeof(w), L("%s : pas d'émulateur sur %s"), L(xf_sys_name(it->sys)), c ? L("cette console") : dst->name);
  return w;
}
/* Nom compare : minuscules, lettres et chiffres seulement, sans (Europe) [!]... ni extension ; un EBOOT.PBP prend
 * le nom de son dossier. "Crash Bandicoot (Europe).chd" et "crash bandicoot.cue" donnent "crashbandicoot". */
static void xf_norm(const char *in, int file, char *out, int n) {
  char t[96];
  snprintf(t, sizeof(t), "%s", in);
  if (file) {
    char *b = strrchr(t, '/');
    if (b && !strcasecmp(b + 1, "EBOOT.PBP")) *b = 0;
    else {
      char *d = strrchr(t, '.');
      if (d && d != t) *d = 0;
    }
  }
  int o = 0, depth = 0;
  for (const char *c = t; *c && o < n - 1; ++c) {
    if (*c == '(' || *c == '[') ++depth;
    else if ((*c == ')' || *c == ']') && depth > 0) --depth;
    else if (!depth && ((*c >= '0' && *c <= '9') || (*c >= 'a' && *c <= 'z'))) out[o++] = *c;
    else if (!depth && *c >= 'A' && *c <= 'Z') out[o++] = *c - 'A' + 'a';
  }
  out[o] = 0;
}
/* Meme jeu : meme systeme et meme fichier, ou meme nom de fichier / meme titre une fois nettoyes. */
static int xf_same(const XfItem *a, const XfItem *b) {
  if (strcmp(a->sys, b->sys)) return 0;
  if (!strcasecmp(a->main, b->main)) return 1;
  char x[96], y[96];
  xf_norm(a->main, 1, x, sizeof(x));
  xf_norm(b->main, 1, y, sizeof(y));
  if (x[0] && !strcmp(x, y)) return 1;
  xf_norm(a->title, 0, x, sizeof(x));
  xf_norm(b->title, 0, y, sizeof(y));
  return x[0] && !strcmp(x, y);
}
static int xf_there(int c, const XfItem *it) {
  const XfSide *o = c ? &xf_mine : &xf_theirs;
  for (int i = 0; i < o->n; ++i)
    if (xf_same(&o->it[i], it)) return 1;
  return 0;
}
static int xf_nchk(int c) {
  XfSide *s = c ? &xf_theirs : &xf_mine;
  int n = 0;
  for (int i = 0; i < s->n; ++i) n += xf_chk[c][i];
  return n;
}
static void xf_start_job(void) {
  XfSide *s = xf_col ? &xf_theirs : &xf_mine;
  xf_job_n = 0;
  xf_all_tot = 0;
  for (int i = 0; i < s->n; ++i)
    if (xf_chk[xf_col][i] && !xf_skip[i]) {
      xf_job_items[xf_job_n++] = i;
      xf_all_tot += s->it[i].size;
    }
  if (!xf_job_n) {
    xf_step = 1;
    return;
  }
  xf_job_send = xf_col == 0;
  xf_cancel = 0;
  xf_done_n = 0;
  xf_all_got = 0;
  xf_job_err[0] = 0;
  xf_cur[0] = 0;
  xf_t0 = sceKernelGetProcessTimeWide();
  xf_job_end = 0;
  xf_job = 1;
  xf_step = 4;
  SceUID th = sceKernelCreateThread("ap_xf_job", xf_job_thread, 0x10000100, 0x10000, 0, 0, NULL);
  if (th < 0 || sceKernelStartThread(th, 0, NULL) < 0) {
    xf_job = 0;
    xf_step = 1;
    snprintf(toast_text, sizeof(toast_text), "%s", L("Transfert impossible"));
    toast_time = 2.5f;
  }
}

/* ---- touches ---- */
static void xf_input(unsigned int pressed) {
  if (!pressed) return;
  ++xf_ui;
  if (xf_step == 5) { /* jeux recus : scanner la bibliotheque en quittant ? */
    if (pressed & (SCE_CTRL_CROSS | SCE_CTRL_CIRCLE)) {
      xf_rescan_req = (pressed & SCE_CTRL_CROSS) != 0;
      xf_need_rescan = 0;
      xf_close();
    }
    return;
  }
  if (xf_remote_busy() && xf_step != 4) { /* fermer couperait le transfert de l'autre appareil */
    if (pressed & SCE_CTRL_CIRCLE) {
      snprintf(toast_text, sizeof(toast_text), "%s", L("Transfert en cours : garde cet écran ouvert jusqu'à la fin"));
      toast_time = 3.0f;
    }
    return;
  }
  if (xf_err[0] && xf_step == 0 && !xf_run) {
    if (pressed & SCE_CTRL_CIRCLE) xf_close();
    return;
  }
  if (xf_step == 0) {
    int n = xf_npeers + 1;
    if ((pressed & SCE_CTRL_LEFT) && xf_psel > 0) --xf_psel;
    if ((pressed & SCE_CTRL_RIGHT) && xf_psel < n - 1) ++xf_psel;
    if (pressed & SCE_CTRL_CROSS) {
      if (xf_loading) return;
      if (xf_psel < xf_npeers) xf_connect(&xf_peers[xf_psel]);
      else kb_start_ex(KB_XF_ADDR, 0, "192.168.");
    }
    if (pressed & SCE_CTRL_TRIANGLE) kb_start_ex(KB_XF_ADDR, 0, "192.168.");
    if (pressed & SCE_CTRL_CIRCLE) xf_close();
    return;
  }
  if (xf_step == 1) {
    static int v[XF_MAXI];
    int n = xf_view(xf_col, v);
    XfSide *s = xf_col ? &xf_theirs : &xf_mine;
    int *sel = &xf_sel[xf_col];
    if (*sel >= n) *sel = n > 0 ? n - 1 : 0;
    if ((pressed & SCE_CTRL_UP) && *sel > 0) --*sel;
    if ((pressed & SCE_CTRL_DOWN) && *sel < n - 1) ++*sel;
    if (pressed & SCE_CTRL_LEFT) xf_col = 0;
    if (pressed & SCE_CTRL_RIGHT) xf_col = 1;
    if (pressed & (SCE_CTRL_SQUARE | SCE_CTRL_CROSS)) {
      if (n > 0 && *sel < n) {
        XfItem *it = &s->it[v[*sel]];
        const char *w = xf_why(xf_col, it);
        if (w[0]) {
          if ((pressed & SCE_CTRL_SQUARE) || !xf_nchk(xf_col)) {
            snprintf(toast_text, sizeof(toast_text), "%s", w);
            toast_time = 2.5f;
          }
        } else if (pressed & SCE_CTRL_SQUARE) xf_chk[xf_col][v[*sel]] ^= 1;
        else if (!xf_nchk(xf_col)) xf_chk[xf_col][v[*sel]] = 1;
      }
      if ((pressed & SCE_CTRL_CROSS) && xf_nchk(xf_col)) xf_step = 2;
    }
    if (pressed & (SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER)) {
      int d = (pressed & SCE_CTRL_RTRIGGER) ? 1 : xf_nsys;
      xf_sysf = (xf_sysf + d) % (xf_nsys + 1);
      xf_sel[0] = xf_sel[1] = 0;
    }
    if (pressed & SCE_CTRL_CIRCLE) {
      xf_step = 0;
      xf_theirs_ready = 0;
    }
    return;
  }
  if (xf_step == 2) {
    if (pressed & SCE_CTRL_CROSS) {
      XfSide *s = xf_col ? &xf_theirs : &xf_mine;
      memset(xf_skip, 0, sizeof(xf_skip));
      xf_confn = xf_confat = 0;
      for (int i = 0; i < s->n; ++i)
        if (xf_chk[xf_col][i] && xf_there(xf_col, &s->it[i])) xf_conf[xf_confn++] = i;
      if (xf_confn) xf_step = 3;
      else xf_start_job();
    }
    if (pressed & SCE_CTRL_CIRCLE) xf_step = 1;
    return;
  }
  if (xf_step == 3) {
    if (pressed & SCE_CTRL_CIRCLE) {
      xf_step = 1;
      return;
    }
    if (pressed & SCE_CTRL_CROSS) ++xf_confat;
    else if (pressed & SCE_CTRL_SQUARE) xf_skip[xf_conf[xf_confat++]] = 1;
    else if (pressed & SCE_CTRL_TRIANGLE)
      while (xf_confat < xf_confn) xf_skip[xf_conf[xf_confat++]] = 1;
    else return;
    if (xf_confat >= xf_confn) xf_start_job();
    return;
  }
  if (xf_step == 4) {
    if (pressed & SCE_CTRL_CIRCLE) xf_cancel = 1;
    if (pressed & SCE_CTRL_TRIANGLE) xf_close();
  }
}

/* ---- dessin ---- */
static void xf_minutes(long long bytes, int vita, char *out, int n) {
  double bps = vita ? 3.5e6 : 9e6;
  int s = (int)(bytes / bps);
  if (s < 60) snprintf(out, n, "%s", L("moins d'une minute"));
  else snprintf(out, n, L("environ %d min"), (s + 59) / 60);
}
static void xf_dialog(float h, float *ox, float *oy, float *ow) {
  fill_rect(0, 0, SCREEN_W, 544, with_alpha(T.bg, 150));
  float w = 600, x = (SCREEN_W - w) / 2, y = (500 - h) / 2;
  soft_shadow(x, y + 10, w, h, 20, 26, C(0, 0, 0, T.light ? 50 : 120));
  round_card(x, y, w, h, 20, T.card, T.acc, 1.0f);
  *ox = x;
  *oy = y;
  *ow = w;
}
static void xf_draw_main(void) {
  xf_poll();
  if (kb_open) return; /* adresse en cours de saisie : le clavier est dessine a sa place */
  if (xf_next_ready) { /* liste de l'autre recue : elle remplace l'ancienne */
    XfSide t = xf_theirs;
    xf_theirs = xf_next;
    xf_next = t;
    xf_next_ready = 0;
    xf_theirs_ready = 1;
    if (xf_step == 1) {
      memset(xf_chk[1], 0, sizeof(xf_chk[1]));
      xf_build_sys();
    }
  }
  if (xf_mine_ready && xf_theirs_ready && xf_step == 0 && !xf_loading) { /* liste recue : on passe aux listes */
    xf_step = 1;
    xf_col = 0;
    xf_sel[0] = xf_sel[1] = 0;
    xf_sysf = 0;
    memset(xf_chk, 0, sizeof(xf_chk));
    xf_build_sys();
  }
  float x = 20, y = 14, w = SCREEN_W - 40, h = 480;
  modal_panel(x, y, w, h, 230);
  char line[220], a[24], b[24];
  draw_text(ST_SEMI, (int)x + 22, (int)y + 38, FS_SECTION, T.text, "Transfert de jeux");
  if (0) {
    long long tot = xf_rx_tot;
    snprintf(line, sizeof(line), L("Réception : %s · %d %%"), xf_rx_name, tot > 0 ? (int)(xf_rx_got * 100 / tot) : 0);
    char ft[120];
    fit_text(ST_SEMI, FS_SMALL, line, 420, ft, sizeof(ft));
    draw_text_right(ST_SEMI, (int)(x + w - 22), (int)y + 36, FS_SMALL, T.acc, ft);
  }
  if (xf_err[0] && xf_step == 0 && !xf_run) {
    draw_wrapped(ST_REG, (int)x + 22, (int)y + 90, FS_BODY, (int)w - 44, 3, 26, T.text_soft, xf_err);
    draw_hints((int)x + 22, 528, FS_SMALL, T.muted, "O Fermer");
    return;
  }
  if (xf_step == 0) {
    draw_wrapped(ST_REG, (int)x + 22, (int)y + 66, FS_SMALL, (int)w - 44, 2, 20, T.muted,
                 "Choisis l'autre appareil. Il doit avoir Area Play ouvert sur ce même écran (Réglages › Réseau › Transfert de jeux).");
    float cw = (w - 44 - 20) / 3;
    int np = xf_npeers;
    for (int i = 0; i <= np && i < 6; ++i) {
      float cx = x + 22 + (i % 3) * (cw + 10), cy = y + 108 + (i / 3) * 78;
      int f = i == xf_psel;
      round_card(cx, cy, cw, 66, 14, f ? T.sel_fill : with_alpha(T.bg, 90), f ? T.acc : T.card_border, 1.0f);
      const XfPeer *p = i < np ? &xf_peers[i] : NULL;
      int vita = p && !strcmp(p->plat, "vita");
      round_rect(cx + 12, cy + 13, 40, 40, 11, p ? (vita ? C(47, 140, 255, 50) : C(139, 92, 246, 50)) : C(255, 255, 255, 25));
      draw_text_center(ST_SEMI, (int)cx + 32, (int)cy + 40, FS_BODY, p ? C(140, 190, 255, 255) : T.text_soft, p ? (vita ? "V" : "A") : "+");
      fit_text(ST_SEMI, FS_BODY, p ? p->name : L("Saisir une adresse"), (int)cw - 76, line, sizeof(line));
      draw_text(ST_SEMI, (int)cx + 62, (int)cy + 29, FS_BODY, T.text, line);
      if (p) snprintf(line, sizeof(line), "%s · %s", vita ? "PS Vita" : !strcmp(p->plat, "android") ? "Android" : p->plat, p->ip);
      fit_text(ST_REG, 15, p ? line : L("Si l'appareil n'apparaît pas"), (int)cw - 76, line, sizeof(line));
      draw_text(ST_REG, (int)cx + 62, (int)cy + 51, 15, T.muted, line);
    }
    float sy = y + h - 138;
    const char *st = xf_loading ? "Connexion..." : xf_err[0] ? xf_err : !xf_mine_ready ? "Préparation de la liste des jeux..." : "Recherche des appareils sur le Wi-Fi...";
    unsigned blink = (sceKernelGetProcessTimeWide() / 400000) & 1;
    vita2d_draw_fill_circle(x + 28, sy - 6, 4, xf_err[0] && !xf_loading ? C(230, 90, 80, 255) : fade(T.acc, blink ? 1.0f : 0.5f));
    draw_text(ST_REG, (int)x + 40, (int)sy, FS_SMALL, T.text_soft, st);
    round_rect(x + 22, sy + 14, w - 44, 98, 12, with_alpha(T.bg, 70));
    draw_wrapped(ST_REG, (int)x + 36, (int)sy + 38, 15, (int)w - 72, 2, 19, T.muted,
                 "Les deux appareils doivent être sur le même Wi-Fi. Fonctionne dans tous les sens, entre Vita et Android.");
    draw_wrapped(ST_REG, (int)x + 36, (int)sy + 82, 15, (int)w - 72, 2, 19, T.muted,
                 "Ce qui passe : jeux rétro, jeux PSP et PS1 (ISO, CSO, EBOOT, même lancés par une bulle), jeux Vita seulement d'une Vita à une autre.");
    draw_hints((int)x + 22, 528, FS_SMALL, T.muted, "X Se connecter;T Saisir une adresse;O Retour");
    return;
  }
  /* listes */
  const XfSide *m = &xf_mine, *t = &xf_theirs;
  snprintf(line, sizeof(line), L("Connecté à %s"), t->name);
  char ft[120];
  fit_text(ST_REG, FS_SMALL, line, 420, ft, sizeof(ft));
  draw_text(ST_REG, (int)x + 22, (int)y + 64, FS_SMALL, T.text_soft, ft);
  tf_size(m->free, a, sizeof(a));
  tf_size(t->free, b, sizeof(b));
  snprintf(line, sizeof(line), L("Espace libre : ici %s · là-bas %s"), a, t->free >= 0 ? b : "?");
  draw_text_right(ST_REG, (int)(x + w - 22), (int)y + 64, 15, T.muted, line);
  float cx = x + 22;
  for (int i = 0; i <= xf_nsys; ++i) {
    const char *c = i ? xf_chip(xf_sys[i - 1]) : L("Tous");
    int cw = text_w(ST_SEMI, 15, c) + 22;
    if (cx + cw > x + w - 130) break;
    int on = i == xf_sysf;
    round_rect(cx, y + 74, cw, 26, 13, on ? T.acc : with_alpha(T.text, 18));
    draw_text_center(ST_SEMI, (int)(cx + cw / 2), (int)y + 92, 15, on ? T.acc_text : T.text_soft, c);
    cx += cw + 6;
  }
  draw_text_right(ST_REG, (int)(x + w - 22), (int)y + 92, 15, T.muted, "L / R : console");
  float lw = (w - 44 - 24) / 2, ly = y + 108, lh = h - 116;
  static int v[XF_MAXI];
  for (int c = 0; c < 2; ++c) {
    float lx = x + 22 + c * (lw + 24);
    const XfSide *sd = c ? t : m;
    int n = xf_view(c, v);
    round_card(lx, ly, lw, lh, 14, with_alpha(T.bg, 60), xf_col == c ? T.acc : T.card_border, 1.0f);
    if (c) snprintf(line, sizeof(line), L("Sur %s"), sd->name);
    else snprintf(line, sizeof(line), "%s", L("Cette console"));
    fit_text(ST_SEMI, FS_SMALL, line, (int)lw - 90, ft, sizeof(ft));
    draw_text(ST_SEMI, (int)lx + 12, (int)ly + 22, FS_SMALL, T.text, ft);
    snprintf(line, sizeof(line), L(n == 1 ? "%d jeu" : "%d jeux"), n);
    draw_text_right(ST_REG, (int)(lx + lw - 12), (int)ly + 22, 15, T.muted, line);
    float rh = 46; /* moins de jeux a la fois, mais lisibles (tailles des polices chargees : 15 et 17) */
    int vis = (int)((lh - 36) / rh), s = xf_sel[c] < n ? xf_sel[c] : (n ? n - 1 : 0);
    int first = s - vis / 2;
    if (first > n - vis) first = n - vis;
    if (first < 0) first = 0;
    if (!n) draw_text_center(ST_REG, (int)(lx + lw / 2), (int)(ly + lh / 2), FS_SMALL, T.muted, c == 0 && !xf_mine_ready ? "Préparation..." : "Aucun jeu");
    for (int i = first; i < n && i < first + vis; ++i) {
      const XfItem *it = &sd->it[v[i]];
      float ry = ly + 32 + (i - first) * rh;
      int cur = xf_col == c && i == s;
      const char *why = xf_why(c, it);
      int chk = xf_chk[c][v[i]];
      if (cur) round_card(lx + 5, ry, lw - 10, rh - 3, 9, T.sel_fill, T.acc, 1.0f);
      unsigned dim = why[0] ? 110 : 255;
      round_outline(lx + 12, ry + 13, 18, 18, 5, with_alpha(T.text_soft, (int)dim));
      if (chk) {
        round_rect(lx + 12, ry + 13, 18, 18, 5, T.acc);
        round_rect(lx + 17, ry + 18, 8, 8, 2, T.acc_text);
      }
      const char *cn = xf_chip(it->sys);
      int chw = text_w(ST_SEMI, 15, cn) + 14;
      if (chw < 36) chw = 36;
      round_rect(lx + 38, ry + 11, chw, 22, 6, with_alpha(T.text, why[0] ? 12 : 26));
      draw_text_center(ST_SEMI, (int)(lx + 38 + chw / 2), (int)ry + 27, 15, with_alpha(T.text_soft, (int)dim), cn);
      float nx = lx + 48 + chw;
      int here = xf_there(c, it) && !why[0];
      float tagw = here ? text_w(ST_SEMI, 15, "Déjà là-bas") + 20 : 0;
      tf_size(it->size, a, sizeof(a));
      float szw = text_w(ST_REG, 15, a) + 16;
      if (cur) { /* ligne choisie : les textes trop longs defilent */
        static int last = -1;
        if (last != c * XF_MAXI + i) {
          last = c * XF_MAXI + i;
          marquee_t0 = g_time;
        }
      }
      draw_marquee(ST_REG, (int)nx, why[0] ? (int)ry + 20 : (int)ry + 28, FS_BODY, (int)(lw - (nx - lx) - szw - tagw - 8),
                   with_alpha(T.text, (int)dim), it->title, cur);
      if (why[0]) draw_marquee(ST_REG, (int)nx, (int)ry + 38, 15, (int)(lw - (nx - lx) - szw - 8), T.muted, why, cur);
      if (here) {
        round_rect(lx + lw - szw - tagw - 4, ry + 11, tagw - 6, 22, 11, C(16, 185, 129, 45));
        draw_text_center(ST_SEMI, (int)(lx + lw - szw - 7 - tagw / 2), (int)ry + 27, 15, C(110, 231, 183, 255), "Déjà là-bas");
      }
      draw_text_right(ST_REG, (int)(lx + lw - 12), (int)ry + 28, 15, T.muted, a);
    }
  }
  int nc = xf_nchk(xf_col);
  snprintf(line, sizeof(line), "S %s;X %s", L("Cocher"), xf_col ? L("Recevoir") : L("Envoyer"));
  if (nc) snprintf(line + strlen(line), sizeof(line) - strlen(line), " (%d)", nc);
  snprintf(line + strlen(line), sizeof(line) - strlen(line), ";C %s;O %s;. %s", L("Console"), L("Retour"), L("Gauche / droite : liste"));
  if (xf_step == 1) {
    draw_hints((int)x + 22, 528, FS_SMALL, T.muted, line);
  }
  /* fenetres par-dessus les listes */
  float dx, dy, dw;
  if (xf_step == 2) {
    const XfSide *src = xf_col ? t : m, *dst = xf_col ? m : t;
    int cnt = 0;
    long long tot = 0;
    char names[160] = "";
    for (int i = 0; i < src->n; ++i)
      if (xf_chk[xf_col][i]) {
        ++cnt;
        tot += src->it[i].size;
        if (strlen(names) < 120) {
          if (names[0]) strcat(names, ", ");
          strncat(names, src->it[i].title, sizeof(names) - strlen(names) - 1);
        }
      }
    xf_dialog(300, &dx, &dy, &dw);
    if (xf_col == 0) snprintf(line, sizeof(line), L(cnt > 1 ? "Envoyer %d jeux vers %s ?" : "Envoyer %d jeu vers %s ?"), cnt, dst->name);
    else snprintf(line, sizeof(line), L(cnt > 1 ? "Recevoir %d jeux de %s ?" : "Recevoir %d jeu de %s ?"), cnt, src->name);
    fit_text(ST_SEMI, FS_BODY + 1, line, (int)dw - 44, ft, sizeof(ft));
    draw_text(ST_SEMI, (int)dx + 22, (int)dy + 38, FS_BODY + 1, T.text, ft);
    char sz[24], est[48], after[24];
    tf_size(tot, sz, sizeof(sz));
    xf_minutes(tot, !strcmp(src->plat, "vita") || !strcmp(dst->plat, "vita"), est, sizeof(est));
    if (dst->free >= 0) tf_size(dst->free - tot, after, sizeof(after));
    else snprintf(after, sizeof(after), "?");
    const char *k[6] = {"Jeux", "Taille", "De", "Vers", "Temps estimé", "Espace libre après"};
    const char *vv[6] = {names, sz, src->name, dst->name, est, after};
    for (int i = 0; i < 6; ++i) {
      draw_text(ST_REG, (int)dx + 22, (int)dy + 80 + i * 30, FS_SMALL, T.muted, k[i]);
      fit_text(ST_SEMI, FS_SMALL, vv[i], (int)dw - 220, ft, sizeof(ft));
      draw_text(ST_SEMI, (int)dx + 190, (int)dy + 80 + i * 30, FS_SMALL,
                i == 5 && dst->free >= 0 && dst->free < tot ? C(255, 138, 128, 255) : T.text, ft);
    }
    draw_hints((int)dx + 22, (int)dy + 300 - 22, FS_SMALL, T.muted, "X Lancer le transfert;O Annuler");
  } else if (xf_step == 3 && xf_confat < xf_confn) {
    const XfSide *src = xf_col ? t : m;
    const XfItem *it = &src->it[xf_conf[xf_confat]];
    xf_dialog(196, &dx, &dy, &dw);
    snprintf(line, sizeof(line), L("Déjà sur %s"), xf_col ? L("cette console") : t->name);
    draw_text(ST_SEMI, (int)dx + 22, (int)dy + 38, FS_BODY + 1, T.text, line);
    tf_size(it->size, a, sizeof(a));
    snprintf(line, sizeof(line), "%s · %s · %s", it->title, L(xf_sys_name(it->sys)), a);
    fit_text(ST_REG, FS_BODY, line, (int)dw - 44, ft, sizeof(ft));
    draw_text(ST_REG, (int)dx + 22, (int)dy + 74, FS_BODY, T.text_soft, ft);
    snprintf(line, sizeof(line), "%s  (%d / %d)", L("Remplacer le jeu qui y est déjà, ou le passer ?"), xf_confat + 1, xf_confn);
    draw_wrapped(ST_REG, (int)dx + 22, (int)dy + 106, FS_SMALL, (int)dw - 44, 2, 20, T.muted, line);
    draw_hints((int)dx + 22, (int)dy + 196 - 22, FS_SMALL, T.muted, "X Remplacer;S Passer;T Passer tous;O Annuler");
  } else if (xf_step == 4) {
    xf_dialog(262, &dx, &dy, &dw);
    snprintf(line, sizeof(line), L(xf_job_send ? "Envoi vers %s" : "Réception depuis %s"), t->name);
    fit_text(ST_SEMI, FS_BODY + 1, line, (int)dw - 44, ft, sizeof(ft));
    draw_text(ST_SEMI, (int)dx + 22, (int)dy + 38, FS_BODY + 1, T.text, ft);
    fit_text(ST_SEMI, FS_BODY, xf_cur, (int)dw - 44, ft, sizeof(ft));
    draw_text(ST_SEMI, (int)dx + 22, (int)dy + 98, FS_BODY, T.text, ft);
    long long got = xf_all_got, tot = xf_all_tot;
    float kk = tot > 0 ? (float)((double)got / (double)tot) : 0;
    if (kk > 1) kk = 1;
    round_rect(dx + 22, dy + 114, dw - 44, 10, 5, with_alpha(T.text, 25));
    round_rect(dx + 22, dy + 114, (dw - 44) * kk < 10 ? 10 : (dw - 44) * kk, 10, 5, T.acc);
    double secs = (sceKernelGetProcessTimeWide() - xf_t0) / 1000000.0, bps = secs > 0.5 ? got / secs : 0;
    char sp[24];
    tf_size(got, a, sizeof(a));
    tf_size(tot, b, sizeof(b));
    tf_size((long long)bps, sp, sizeof(sp));
    if (bps > 1024 && tot > got) {
      int left = (int)((tot - got) / bps);
      if (left >= 60) snprintf(line, sizeof(line), L("%s / %s · %s/s · encore %d min"), a, b, sp, (left + 59) / 60);
      else snprintf(line, sizeof(line), L("%s / %s · %s/s · encore %d s"), a, b, sp, left);
    } else {
      snprintf(line, sizeof(line), "%s / %s", a, b);
    }
    draw_text(ST_REG, (int)dx + 22, (int)dy + 150, FS_SMALL, T.text_soft, line);
    snprintf(line, sizeof(line), L("Jeu %d sur %d"), xf_done_n + 1 > xf_job_n ? xf_job_n : xf_done_n + 1, xf_job_n);
    if (xf_cancel) snprintf(line + strlen(line), sizeof(line) - strlen(line), " · %s", L("arrêt..."));
    draw_text(ST_REG, (int)dx + 22, (int)dy + 178, 15, T.muted, line);
    int ji = xf_done_n < xf_job_n ? xf_done_n : xf_job_n - 1;
    if (ji >= 0 && !strcmp((xf_job_send ? m : t)->it[xf_job_items[ji]].sys, "vita"))
      draw_wrapped(ST_REG, (int)dx + 22, (int)dy + 204, 15, (int)dw - 44, 2, 18, T.muted,
                   "Jeu Vita : installé par la console une fois tous les fichiers arrivés.");
    draw_hints((int)dx + 22, (int)dy + 262 - 22, FS_SMALL, T.muted, "T Continuer en arrière-plan;O Arrêter");
  }
}
/* L'autre appareil recoit ou envoie un jeu par celui-ci : fenetre de suivi. */
static void xf_draw_remote(void) {
  if (xf_remote_busy() && xf_step != 4) { /* l'autre appareil recoit ou envoie un jeu par celui-ci */
    float dx, dy, dw;
    xf_dialog(214, &dx, &dy, &dw);
    int rx = xf_rx_busy || xf_rx_last > xf_tx_last;
    char ln[200], fx[200], a2[24], b2[24];
    draw_text(ST_SEMI, (int)dx + 22, (int)dy + 38, FS_BODY + 1, T.text,
              L(rx ? "Réception d'un jeu" : "Envoi d'un jeu vers l'autre appareil"));
    fit_text(ST_SEMI, FS_BODY, rx ? xf_rx_game : xf_tx_name, (int)dw - 44, fx, sizeof(fx));
    draw_text(ST_SEMI, (int)dx + 22, (int)dy + 74, FS_BODY, T.text, fx);
    long long got = rx ? xf_rx_sum + (xf_rx_busy ? xf_rx_got : 0) : xf_tx_got;
    long long tot = rx ? xf_rx_gtot : xf_tx_tot;
    float kk = tot > 0 ? (float)((double)got / (double)tot)
                       : (xf_rx_tot > 0 && xf_rx_busy ? (float)((double)xf_rx_got / (double)xf_rx_tot) : 1);
    if (kk > 1) kk = 1;
    round_rect(dx + 22, dy + 88, dw - 44, 10, 5, with_alpha(T.text, 25));
    round_rect(dx + 22, dy + 88, (dw - 44) * kk < 10 ? 10 : (dw - 44) * kk, 10, 5, T.acc);
    tf_size(got, a2, sizeof(a2));
    tf_size(tot, b2, sizeof(b2));
    /* vitesse et temps restant, comme chez celui qui commande */
    double secs = (sceKernelGetProcessTimeWide() - (rx ? xf_rx_t0 : xf_tx_t0)) / 1000000.0, bps = secs > 0.5 ? got / secs : 0;
    char sp[24];
    tf_size((long long)bps, sp, sizeof(sp));
    if (tot <= 0) snprintf(ln, sizeof(ln), L("%s reçus"), a2);
    else snprintf(ln, sizeof(ln), "%s / %s", a2, b2);
    if (bps > 1024) snprintf(ln + strlen(ln), sizeof(ln) - strlen(ln), " · %s/s", sp);
    if (bps > 1024 && tot > got) {
      int left = (int)((tot - got) / bps);
      strncat(ln, " · ", sizeof(ln) - strlen(ln) - 1);
      if (left >= 60) snprintf(ln + strlen(ln), sizeof(ln) - strlen(ln), L("encore %d min"), (left + 59) / 60);
      else snprintf(ln + strlen(ln), sizeof(ln) - strlen(ln), L("encore %d s"), left);
    }
    draw_text(ST_REG, (int)dx + 22, (int)dy + 124, FS_SMALL, T.text_soft, ln);
    draw_text(ST_REG, (int)dx + 22, (int)dy + 152, 15, T.muted, "Le transfert se commande depuis l'autre appareil.");
    draw_text(ST_SEMI, (int)dx + 22, (int)dy + 186, FS_SMALL, T.acc,
              "Ne peut pas être fermée : elle se fermera seule à la fin du transfert.");
  }
}
static void xf_draw(void) {
  xf_draw_main();
  if (xf_step == 5 && !kb_open) {
    float dx, dy, dw;
    xf_dialog(196, &dx, &dy, &dw);
    draw_text(ST_SEMI, (int)dx + 22, (int)dy + 38, FS_BODY + 1, T.text, "Des jeux ont été reçus");
    draw_wrapped(ST_REG, (int)dx + 22, (int)dy + 76, FS_SMALL, (int)dw - 44, 3, 22, T.text_soft,
                 "Scanner la bibliothèque maintenant pour les voir ? Avec beaucoup de jeux, ça peut prendre un moment. Tu peux aussi le faire plus tard (Réglages › Scanner la bibliothèque).");
    draw_hints((int)dx + 22, (int)dy + 196 - 22, FS_SMALL, T.muted, "X Scanner maintenant;O Plus tard");
    return;
  }
  if (!kb_open) xf_draw_remote();
}
