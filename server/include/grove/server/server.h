#ifndef GROVE_SERVER_SERVER_H
#define GROVE_SERVER_SERVER_H

/* Runs Grove's stdio Language Server Protocol endpoint. The entry point emits
 * protocol data only on stdout; operational logs belong on stderr. */
int grove_server_main(int argc, char **argv);

#endif
