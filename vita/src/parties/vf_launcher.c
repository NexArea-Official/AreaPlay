/* Area Play - bulle "Area Play Launcher" creee toute seule (1.3). Partie de main.c (incluse par lui).
 *
 * Les ISO PSP sans bulle se lancent par une bulle relais d'Adrenaline Bubble Manager (vf_bibliotheque.c).
 * Si la console a des ISO, pas encore de bulle relais, mais au moins une bulle ABM : Area Play en fait une copie
 * (son eboot.bin et ses modules, rien d'ABM n'est livre avec Area Play), avec son propre nom, son icone et sa
 * LiveArea (app0:launcher, launcher/generer_launcher.py), puis l'installe avec l'installateur du systeme,
 * comme l'Updater. Sans bulle ABM : la fenetre d'aide explique quoi faire (une seule fois). */

#define LC_ID "ARPL00003"
#define LC_TMP "ux0:temp/areaplay_launcher"
#define LC_SRC "app0:launcher"
static volatile int lc_state; /* 0 rien, 1 en cours, 2 installee, -1 echec */
static int lc_tried;

/* Ecrit une chaine dans un param.sfo, a sa place (dans la longueur prevue pour la cle). 1 si ok. */
static int sfo_set(unsigned char *d, int len, const char *key, const char *val) {
  if (len < 20 || memcmp(d, "\0PSF", 4) != 0) return 0;
  unsigned key_off = rd32(d + 8), data_off = rd32(d + 12), count = rd32(d + 16);
  for (unsigned i = 0; i < count && i < 256; ++i) {
    unsigned char *e = d + 20 + i * 16;
    if (20 + i * 16 + 16 > (unsigned)len) break;
    unsigned koff = key_off + rd16(e), maxlen = rd32(e + 8), doff = data_off + rd32(e + 12);
    if (koff >= (unsigned)len || strcmp((const char *)d + koff, key) != 0) continue;
    unsigned n = (unsigned)strlen(val) + 1;
    if (n > maxlen || doff + maxlen > (unsigned)len) return 0;
    memset(d + doff, 0, maxlen);
    memcpy(d + doff, val, n);
    e[4] = (unsigned char)n; /* longueur (petit-boutiste) */
    e[5] = (unsigned char)(n >> 8);
    e[6] = e[7] = 0;
    return 1;
  }
  return 0;
}

/* Bulle ABM a copier : data/boot.bin commence par "ABB", eboot.bin present. */
static int lc_source(char *out, int n) {
  SceUID d = sceIoDopen("ux0:app");
  if (d < 0) return 0;
  SceIoDirent e;
  int found = 0;
  while (!found) {
    memset(&e, 0, sizeof(e));
    if (sceIoDread(d, &e) <= 0) break;
    if (!SCE_S_ISDIR(e.d_stat.st_mode) || strlen(e.d_name) != 9 || strcmp(e.d_name, LC_ID) == 0 ||
        strcmp(e.d_name, ADR_LAUNCHER_ID) == 0)
      continue;
    char p[96];
    unsigned char m[4] = {0};
    snprintf(p, sizeof(p), "ux0:app/%s/eboot.bin", e.d_name);
    if (!file_exists(p)) continue;
    snprintf(p, sizeof(p), "ux0:app/%s/data/boot.bin", e.d_name);
    if (read_file(p, m, 4) == 4 && memcmp(m, "ABB", 3) == 0) {
      snprintf(out, n, "%s", e.d_name);
      found = 1;
    }
  }
  sceIoDclose(d);
  return found;
}

/* Copie un dossier, sauf ce qu'Area Play remplace (rel : chemin dans la bulle). */
static int lc_copy_tree(const char *src, const char *dst, const char *rel) {
  static const char *skip[] = {"data", "sce_pfs", "sce_sys/package", "sce_sys/livearea", "sce_sys/param.sfo",
                               "sce_sys/icon0.png", "sce_sys/pic0.png", "sce_sys/clearsign", "sce_sys/keystone"};
  for (int i = 0; i < LEN(skip); ++i)
    if (strcmp(rel, skip[i]) == 0) return 1;
  SceUID d = sceIoDopen(src);
  if (d < 0) return tool_copy(src, dst);
  sceIoMkdir(dst, 0777);
  SceIoDirent e;
  int ok = 1;
  while (ok) {
    memset(&e, 0, sizeof(e));
    if (sceIoDread(d, &e) <= 0) break;
    if (e.d_name[0] == '.') continue;
    char s[256], t[256], r[128];
    snprintf(s, sizeof(s), "%s/%s", src, e.d_name);
    snprintf(t, sizeof(t), "%s/%s", dst, e.d_name);
    snprintf(r, sizeof(r), "%s%s%s", rel, rel[0] ? "/" : "", e.d_name);
    ok = lc_copy_tree(s, t, r);
  }
  sceIoDclose(d);
  return ok;
}

static char lc_from[16];
static int lc_thread(SceSize a, void *b) {
  (void)a;
  (void)b;
  char l[160], p[128], q[128];
  while (tool_busy) sceKernelDelayThread(200 * 1000); /* l'Updater s'installe peut-etre (meme installateur) */
  tool_rmtree(LC_TMP);
  sceIoMkdir("ux0:temp", 0777);
  snprintf(p, sizeof(p), "ux0:app/%s", lc_from);
  int ok = lc_copy_tree(p, LC_TMP, "");
  static const char *ours[] = {"sce_sys/icon0.png", "sce_sys/livearea/contents/template.xml",
                               "sce_sys/livearea/contents/bg0.png", "sce_sys/livearea/contents/startup.png",
                               "sce_sys/package/head.bin"};
  for (int i = 0; ok && i < LEN(ours); ++i) {
    snprintf(p, sizeof(p), LC_SRC "/%s", ours[i]);
    snprintf(q, sizeof(q), LC_TMP "/%s", ours[i]);
    ok = tool_copy(p, q);
  }
  if (ok) { /* param.sfo de la bulle copiee : nouveau nom, nouvel identifiant */
    unsigned char sfo[4096]; /* pile du fil : 64 Ko */
    snprintf(p, sizeof(p), "ux0:app/%s/sce_sys/param.sfo", lc_from);
    int n = read_file(p, sfo, sizeof(sfo));
    ok = n > 0 && sfo_set(sfo, n, "TITLE_ID", LC_ID) && sfo_set(sfo, n, "TITLE", "Area Play Launcher");
    sfo_set(sfo, n, "STITLE", "Area Play Launcher");
    sfo_set(sfo, n, "CONTENT_ID", "EP9000-" LC_ID "_00-0000000000000000");
    if (ok) {
      SceUID f = sceIoOpen(LC_TMP "/sce_sys/param.sfo", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
      ok = f >= 0 && sceIoWrite(f, sfo, n) == n;
      if (f >= 0) sceIoClose(f);
    }
  }
  snprintf(l, sizeof(l), "bulle de lancement : copie de %s %s", lc_from, ok ? "ok" : "ECHEC");
  log_line(l);
  int r = -1, res = -1, st = 1, inited = 0;
  if (ok) {
    r = promoter_load();
    if (r >= 0) {
      r = scePromoterUtilityInit();
      inited = r >= 0;
    }
    if (r >= 0) r = scePromoterUtilityPromotePkgWithRif(LC_TMP, 1);
    for (int k = 0; r >= 0 && k < 600; ++k) { /* 60 s au plus */
      int g = scePromoterUtilityGetState(&st);
      if (g < 0 || st == 0) break;
      sceKernelDelayThread(100 * 1000);
    }
    if (r >= 0) {
      r = scePromoterUtilityGetResult(&res);
      if (r >= 0) r = res;
    }
    if (inited) scePromoterUtilityExit();
  }
  tool_rmtree(LC_TMP);
  ok = ok && r >= 0 && file_exists("ux0:app/" LC_ID "/eboot.bin");
  if (ok) { /* data/boot.bin : c'est a lui qu'Area Play reconnait une bulle relais */
    sceIoMkdir("ux0:app/" LC_ID "/data", 0777);
    snprintf(p, sizeof(p), "ux0:app/%s/data/boot.bin", lc_from);
    ok = tool_copy(p, "ux0:app/" LC_ID "/data/boot.bin");
  }
  snprintf(l, sizeof(l), "bulle de lancement : installation %s (%08X)", ok ? "ok" : "ECHEC", (unsigned)r);
  log_line(l);
  lc_state = ok ? 2 : -1;
  return 0;
}

/* Fil principal : faut-il creer la bulle ? 1 si la creation commence (pas besoin de l'aide). */
static int lc_maybe_start(void) {
  if (lc_tried || adr_relay_id()[0] || !file_exists(ADR_BOOTER) || !file_exists(LC_SRC "/sce_sys/package/head.bin"))
    return 0;
  lc_tried = 1;
  if (!lc_source(lc_from, sizeof(lc_from))) return 0;
  lc_state = 1;
  SceUID th = sceKernelCreateThread("ap_launcher", lc_thread, 0x10000100, 0x10000, 0, 0, NULL);
  if (th < 0 || sceKernelStartThread(th, 0, NULL) < 0) lc_thread(0, NULL);
  return 1;
}

/* Fil principal, a chaque image : la bulle est prete -> les ISO apparaissent. */
static void lc_poll(void) {
  if (lc_state == 2) {
    lc_state = 0;
    adr_relay_find();
    rescan_library();
    snprintf(toast_text, sizeof(toast_text), "%s", L("Bulle « Area Play Launcher » installée : vos ISO PSP sont prêts"));
    toast_time = 4.0f;
  } else if (lc_state == -1) {
    lc_state = 0;
    snprintf(toast_text, sizeof(toast_text), "%s", L("Bulle de lancement : installation impossible (voir log.txt)"));
    toast_time = 4.0f;
    if (!file_exists(AIDE_LAUNCHER_FLAG)) aide_open = 1;
  }
}
