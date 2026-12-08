.PHONY: test syntax sim simack simweather simheat clean
# Kiểm thử lõi trên máy tính (cần g++).   make test
test:
	g++ -std=gnu++17 -O1 -Wall -Wextra -Iinclude test/test_core.cpp src/trap_core.cpp -o test/test_core && ./test/test_core
sim:
	g++ -std=gnu++17 -O1 -Itest/shim -Iinclude test/sim_host.cpp src/trap_core.cpp -o test/sim_host && ./test/sim_host
syntax:
	g++ -std=gnu++17 -fsyntax-only -Wall -Wextra -Itest/shim -Iinclude src/main.cpp && echo "main.cpp: cu phap OK"
simack:
	g++ -std=gnu++17 -O1 -Itest/shim -Iinclude test/sim_host.cpp src/trap_core.cpp -o test/sim_host && ./test/sim_host ack
simweather:
	g++ -std=gnu++17 -O1 -Itest/shim -Iinclude test/sim_host.cpp src/trap_core.cpp -o test/sim_host && ./test/sim_host weather
simheat:
	g++ -std=gnu++17 -O1 -Itest/shim -Iinclude test/sim_host.cpp src/trap_core.cpp -o test/sim_host && ./test/sim_host heat
clean:
	rm -f test/test_core
