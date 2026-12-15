## Axia Traductor 3.4 (20261215)

El graficador muestra por defecto solo la trayectoria; la simulación del
desbaste pasa a ser opcional.

### Graficador

- La simulación del material que se va quitando es ahora una opción del menú
  `Graficador`: "Simular el desbaste (aproximado)". Viene apagada, también en
  las PC que la tenían encendida con una versión anterior, y después recuerda
  lo que elija cada usuario. Es aproximada porque no se conoce la geometría
  real de cada herramienta.
- Corregido el desbaste interior: en los programas que no traen las medidas
  del tubo en el encabezado, esas pasadas no quitaban material. El diámetro
  interior se estima ahora a partir de la pasada interior más chica.
- "Medidas del tubo..." permite cargar a mano los diámetros exterior e
  interior para el programa abierto. Solo cambia el dibujo: el programa no se
  modifica.
- Si el tubo es estimado, la barra de estado muestra las medidas usadas.
- El aviso "rápido dentro del material" sale de la simulación: aparece solo
  con la simulación o la vista 3D activas.

### Instalación

Descomprimir `traductor-windows-3.4.zip` sobre la carpeta de la versión
anterior. `machines.json`, `templates.json` y `tools.json` se conservan.

Verificar siempre el programa convertido antes de ejecutarlo en un torno.
