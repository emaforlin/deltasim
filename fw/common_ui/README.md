# Common UI - Generated Files

⚠️ **IMPORTANTE**: Esta carpeta contiene archivos generados automáticamente por SquareLine Studio.

## NO EDITAR MANUALMENTE

Todos los archivos `.c`, `.h` y fuentes se regeneran automáticamente cuando exportas desde SquareLine Studio.

## Configuración de CMake

La herramienta externa genera un `CMakeLists.txt` en esta carpeta, pero **NO SE USA**.

**La configuración de compilación real está en:** [`../CMakeLists.txt`](../CMakeLists.txt)

Esto evita que la configuración de CMake se sobrescriba en cada exportación.

## Flujo de trabajo

1. Modifica la UI en SquareLine Studio
2. Exporta a esta carpeta (common_ui)
3. Si se añaden/eliminan archivos, actualiza la lista `COMMON_UI_SOURCES` en `libs/CMakeLists.txt`
4. Recompila el proyecto

## Lista de archivos actual

Si agregas nuevos archivos `.c` en la exportación, añádelos a `COMMON_UI_SOURCES` en [`libs/CMakeLists.txt`](../CMakeLists.txt):

```cmake
set(COMMON_UI_SOURCES
    common_ui/components/ui_comp_engagedgear.c
    common_ui/components/ui_comp_laptimes.c
    common_ui/components/ui_comp_speedometer.c
    common_ui/components/ui_comp.c
    common_ui/screens/ui_Screen1.c
    common_ui/ui.c
    common_ui/components/ui_comp_hook.c
    common_ui/ui_helpers.c
    common_ui/fonts/ui_font_Roboto100.c
    common_ui/fonts/ui_font_Roboto150.c
    common_ui/fonts/ui_font_Roboto220.c
    common_ui/fonts/ui_font_Roboto24.c
)
```
