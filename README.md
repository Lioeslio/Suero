# Suero
Sintetizador wavetable didáctico VST3 para Windows 10 (64 bits) y FL Studio 21.

## Cómo funciona
- **Tablas de onda:** 8 formas (Seno, Sierra, Cuadrada, Triangular, Pulso, Vocal, Campana, Ruido) generadas por código sumando armónicos.
- **Posición:** mezcla entre tablas consecutivas. Al girar el knob Posición, el sonido cambia de forma continua.
- **Unísono:** de 1 a 3 voces desafinadas (knob Unísono y Detune).
- **Filtro:** paso bajo con resonancia y un LFO que mueve el corte.
- **Envolvente:** Ataque, Caída, Sostenido y Liberación.

Los comentarios del código explican cada parte. Empieza por `WaveBank` y `Voice`.

## Compilar en GitHub
1. Crea un repositorio `Suero` y sube el contenido de la carpeta (incluida `.github`).
2. Pestaña Actions > "Compilar Suero" > espera a que salga en verde.
3. Descarga `Suero-VST3-Windows` desde Artifacts.

## Instalar en FL Studio 21
1. Copia `Suero.vst3` en `C:\Program Files\Common Files\VST3`.
2. Options > Manage plugins > Find installed plugins.
3. Añádelo desde el Channel rack.

JUCE tiene su propia licencia (AGPLv3 o comercial): revísala antes de distribuir.
