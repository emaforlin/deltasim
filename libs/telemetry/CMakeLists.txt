# Check if we're being built as an ESP-IDF component
if(DEFINED IDF_PATH)
	# ESP-IDF component mode
	idf_component_register(
		SRCS "telemetry_consumer.c"
		INCLUDE_DIRS "."
	)
else()
	# Standard CMake mode
	cmake_minimum_required(VERSION 3.23)

	project(Telemetry VERSION 1.0.0 LANGUAGES C)

	add_library(telemetry)
	add_library(SimRacing::Telemetry ALIAS telemetry)

	target_sources(telemetry
		PRIVATE
			telemetry_consumer.c
		PUBLIC
			FILE_SET HEADERS
			FILES telemetry_consumer.h telemetry_protocol.h
	)

	target_include_directories(telemetry
		PUBLIC
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
			$<INSTALL_INTERFACE:include>
	)

	set_target_properties(telemetry PROPERTIES
		C_STANDARD 99
		VERSION ${PROJECT_VERSION}
	)
endif()
