# Publicar el Instalador Web en GitHub Pages (+ Auto-descarga 1-clic de Packs HD)

El instalador web en `docs/` ya está 100% listo para:
1. **Ejecución local** (detecta los 4 packs HD al instante desde tu carpeta `switch_sd/`).
2. **GitHub Pages** (`https://markaurel13.github.io/defjamHD_nx/`).

---

## 1. Probar en local ahora mismo

```bash
python3 tools/serve_installer.py --open
```

Esto abre `http://127.0.0.1:8080/` y mapea automáticamente `/mods/` a `switch_sd/switch/defjamx_re/mods/` **sin duplicar los 1.77 GB en disco**.

---

## 2. Activar GitHub Pages en tu repositorio

1. Sube los cambios de `docs/` y `.gitignore` a la rama `main`.
2. Ve a **Settings → Pages** en `https://github.com/markaurel13/defjamHD_nx`.
3. En **Source**, elige **Deploy from a branch** → Rama **`main`** → Carpeta **`/docs`**.
4. Tu instalador quedará publicado en: `https://markaurel13.github.io/defjamHD_nx/`

> `docs/release/defjamx.nro` (~21 MB) y `docs/release/es-zarf/` (~16.4 MB) caben directo dentro del límite de 100 MB por archivo de GitHub Pages.

---

## 3. Activar auto-descarga 1-clic de los 4 Packs HD (~1.77 GB) en GitHub Pages

Los archivos `.hdpack` pesan entre 240 MB y 890 MB cada uno, así que no caben en el repo de GitHub Pages. Para que cualquier jugador los descargue **en 1 clic dentro del instalador** (sin salir de la página):

### Opción recomendada: HuggingFace Dataset (gratis, sin tarjeta, con CORS)
1. Crea un dataset público en [huggingface.co/new-dataset](https://huggingface.co/new-dataset), por ejemplo `markaurel13/defjam-ffny-nx-hdpacks`.
2. Prepara una carpeta limpia con los 4 packs:
   ```bash
   python3 tools/sync_installer_release.py --export-hdpacks /tmp/defjam_hdpacks_upload
   ```
3. Sube las 4 carpetas (`menu-ui-hd-wide-v1-7-1`, `hd-fighter-portraits-v1-0-1`, `hd-fighters-v1-1-0`, `hd-textures-high-v1-1-0`) a la raíz del dataset.
4. Actualiza `manifest.json` con la URL base `resolve/main`:
   ```bash
   python3 tools/sync_installer_release.py \
     --remote-base "https://huggingface.co/datasets/markaurel13/defjam-ffny-nx-hdpacks/resolve/main"
   ```
5. Haz push de `docs/release/manifest.json`. ¡Listo! El instalador mostrará **☁ Auto-descarga 1-clic** en los 4 packs.

### Opción alternativa: Cloudflare R2
Sube las mismas 4 carpetas a un bucket público R2 con CORS (`AllowedOrigins: ["*"]`, `AllowedMethods: ["GET", "HEAD"]`) y pasa esa URL a `--remote-base`.

---

## 4. Actualizar `defjamx.nro` en futuros releases

Cada vez que recompiles una nueva versión de `defjamx.nro`:

```bash
python3 tools/sync_installer_release.py --version 1.0.1-remastered
```

Esto copia `switch_sd/switch/defjamx_re/defjamx.nro` y `LICENSES.txt` a `docs/release/` y recalcula automáticamente el SHA-256 y tamaños en `docs/release/manifest.json`.
