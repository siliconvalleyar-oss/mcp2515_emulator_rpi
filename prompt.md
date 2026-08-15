#hacer pruebas remotas cmo compilar y ejecutar codigo , leer docs/WORKFLOW.md
#la ruta es
USER="pi"
HOSTANME="raspi.local"
LINK="/home/pi/src/mcp2515_emulator_rpi"
el password fue generado con export SSHPASS

ssh $USER@$HOSTANME "$LINK  && git pull && make -j4 && make run"

#la compilacion solo es remota , no compilar local no es necesario , la compilacion es la raspberry

#leer docs/LEARNINGS.md
