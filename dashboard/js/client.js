/*
 * AHS-RTOS Phase 21 Dashboard — REST API Client
 *
 * Responsibilities:
 *   - Communicate exclusively with the Phase 20 REST API.
 *   - Perform health checks.
 *   - Submit experiment requests.
 *   - Normalize transport/API failures into ApiError.
 *
 * This module MUST NOT:
 *   - implement scheduling
 *   - execute workloads
 *   - parse workload files
 *   - calculate scheduler decisions
 *   - fabricate experiment results
 *
 * API:
 *   GET  /health
 *   GET  /schedulers
 *   POST /experiments
 */

(function (global) {
  "use strict";

  var DEFAULT_TIMEOUT_MS = 20000;

  /*
   * ---------------------------------------------------------------
   * ApiError
   * ---------------------------------------------------------------
   */

  function ApiError(
    message,
    status,
    body
  ) {
    this.name = "ApiError";
    this.message =
      message ||
      "The API request failed.";

    this.status =
      status || 0;

    this.body =
      body || null;

    this.code =
      "request_failed";

    this.field =
      "";
  }

  ApiError.prototype =
    Object.create(
      Error.prototype
    );

  ApiError.prototype.constructor =
    ApiError;

  /*
   * ---------------------------------------------------------------
   * ApiClient
   * ---------------------------------------------------------------
   */

  function ApiClient(
    baseUrl,
    timeoutMs
  ) {
    this.baseUrl =
      (baseUrl || "")
        .replace(
          /\/+$/,
          ""
        );

    this.timeoutMs =
      typeof timeoutMs ===
        "number" &&
      timeoutMs > 0
        ? timeoutMs
        : DEFAULT_TIMEOUT_MS;
  }

  /*
   * ---------------------------------------------------------------
   * Public API
   * ---------------------------------------------------------------
   */

  ApiClient.prototype.getHealth =
    function () {
      return this.request(
        "GET",
        "/health",
        null
      );
    };

  ApiClient.prototype.getSchedulers =
    function () {
      return this.request(
        "GET",
        "/schedulers",
        null
      );
    };

  ApiClient.prototype.postExperiment =
    function (payload) {
      return this.request(
        "POST",
        "/experiments",
        payload
      );
    };

  ApiClient.prototype.compareRun = function (payload) {
    return this.request("POST", "/comparisons/run", payload);
  };

  ApiClient.prototype.classifyWorkload = function (payload) {
    return this.request("POST", "/workloads/classify", payload);
  };

  ApiClient.prototype.validateStoredExperiment = function (id) {
    return this.request("POST", "/experiments/" + encodeURIComponent(id) + "/validate", {});
  };

  ApiClient.prototype.getBenchmarkProfiles =
    function () {
      return this.request(
        "GET",
        "/benchmarks/profiles",
        null
      );
    };

  ApiClient.prototype.postBenchmark =
    function (payload) {
      return this.request(
        "POST",
        "/benchmarks",
        payload
      );
    };

  ApiClient.prototype.listBenchmarks =
    function () {
      return this.request(
        "GET",
        "/benchmarks",
        null
      );
    };

  ApiClient.prototype.getBenchmark =
    function (id) {
      return this.request(
        "GET",
        "/benchmarks/" + encodeURIComponent(id),
        null
      );
    };

  ApiClient.prototype.getBenchmarkSummary =
    function (id) {
      return this.request(
        "GET",
        "/benchmarks/" + encodeURIComponent(id) + "/summary",
        null
      );
    };

  ApiClient.prototype.getBenchmarkRaw =
    function (id) {
      return this.request(
        "GET",
        "/benchmarks/" + encodeURIComponent(id) + "/raw",
        null
      );
    };

  ApiClient.prototype.postBenchmarkReplay =
    function (id, payload) {
      return this.request(
        "POST",
        "/benchmarks/" + encodeURIComponent(id) + "/replay",
        payload || {}
      );
    };

  ApiClient.prototype.getVersion =
    function () {
      return this.request(
        "GET",
        "/version",
        null
      );
    };

  ApiClient.prototype.listExperiments =
    function () {
      return this.request(
        "GET",
        "/experiments/list",
        null
      );
    };

  ApiClient.prototype.getExperiment =
    function (id) {
      return this.request(
        "GET",
        "/experiments/" + encodeURIComponent(id),
        null
      );
    };

  ApiClient.prototype.getExperimentManifest =
    function (id) {
      return this.request(
        "GET",
        "/experiments/" + encodeURIComponent(id) + "/manifest",
        null
      );
    };

  ApiClient.prototype.getExperimentRequest =
    function (id) {
      return this.request(
        "GET",
        "/experiments/" + encodeURIComponent(id) + "/request",
        null
      );
    };

  ApiClient.prototype.getExperimentResult =
    function (id) {
      return this.request(
        "GET",
        "/experiments/" + encodeURIComponent(id) + "/result",
        null
      );
    };

  ApiClient.prototype.postExperimentReplay =
    function (id) {
      return this.request(
        "POST",
        "/experiments/" + encodeURIComponent(id) + "/replay",
        {}
      );
    };

  ApiClient.prototype.postExperimentValidate =
    function (payload) {
      return this.request(
        "POST",
        "/experiments/validate",
        payload
      );
    };

  /*
   * ---------------------------------------------------------------
   * Request
   * ---------------------------------------------------------------
   */

  ApiClient.prototype.request =
    function (
      method,
      path,
      body
    ) {
      var self =
        this;

      if (
        typeof fetch !==
        "function"
      ) {
        return Promise.reject(
          createApiError(
            "This browser does not support fetch.",
            0,
            null,
            "browser_unsupported",
            ""
          )
        );
      }

      var controller =
        typeof AbortController !==
        "undefined"
          ? new AbortController()
          : null;

      var timer =
        controller
          ? setTimeout(
              function () {
                controller.abort();
              },
              self.timeoutMs
            )
          : null;

      var options = {
        method:
          method,

        headers: {
          "Content-Type":
            "application/json",
          "Accept":
            "application/json"
        }
      };

      if (controller) {
        options.signal =
          controller.signal;
      }

      if (
        body !== null &&
        body !== undefined
      ) {
        try {
          options.body =
            JSON.stringify(
              body
            );
        } catch (error) {
          if (timer) {
            clearTimeout(
              timer
            );
          }

          return Promise.reject(
            createApiError(
              "The request payload could not be serialized.",
              0,
              null,
              "serialization_error",
              ""
            )
          );
        }
      }

      var requestUrl =
        self.baseUrl +
        path;

      return fetch(
        requestUrl,
        options
      )
        .then(
          function (
            response
          ) {
            return response
              .text()
              .then(
                function (
                  text
                ) {
                  return {
                    status:
                      response.status,

                    ok:
                      response.ok,

                    text:
                      text
                  };
                }
              );
          }
        )

        .then(
          function (
            result
          ) {
            var parsed =
              parseResponseBody(
                result.text
              );

            /*
             * Successful HTTP response.
             */
            if (
              result.status >=
                200 &&
              result.status <
                300
            ) {
              /*
               * Successful API responses are expected to be JSON.
               */
              if (
                result.text &&
                parsed === null
              ) {
                throw createApiError(
                  "The API returned malformed JSON.",
                  result.status,
                  result.text,
                  "malformed_json",
                  ""
                );
              }

              return parsed;
            }

            /*
             * Structured API error.
             */
            throw createHttpApiError(
              result.status,
              parsed,
              result.text
            );
          }
        )

        .catch(
          function (
            error
          ) {
            if (timer) {
              clearTimeout(
                timer
              );
            }

            /*
             * AbortController timeout.
             */
            if (
              error &&
              error.name ===
                "AbortError"
            ) {
              throw createApiError(
                "The API request timed out.",
                0,
                null,
                "timeout",
                ""
              );
            }

            /*
             * Preserve our typed errors.
             */
            if (
              error instanceof
              ApiError
            ) {
              throw error;
            }

            /*
             * Network / browser failure.
             */
            throw createApiError(
              "Could not reach the AHS-RTOS API (" +
                (
                  error &&
                  error.message
                    ? error.message
                    : "network failure"
                ) +
                ").",
              0,
              null,
              "network_error",
              ""
            );
          }
        )

        .then(
          function (
            result
          ) {
            /*
             * Defensive cleanup in case the previous
             * promise branch returned normally.
             */
            if (timer) {
              clearTimeout(
                timer
              );
            }

            return result;
          }
        );
    };

  /*
   * ---------------------------------------------------------------
   * Response parsing
   * ---------------------------------------------------------------
   */

  function parseResponseBody(
    text
  ) {
    if (
      !text ||
      !String(text).trim()
    ) {
      return null;
    }

    try {
      return JSON.parse(
        text
      );
    } catch (error) {
      return null;
    }
  }

  /*
   * ---------------------------------------------------------------
   * Error construction
   * ---------------------------------------------------------------
   */

  function createApiError(
    message,
    status,
    body,
    code,
    field
  ) {
    var error =
      new ApiError(
        message,
        status,
        body
      );

    error.code =
      code ||
      "request_failed";

    error.field =
      field || "";

    return error;
  }

  function createHttpApiError(
    status,
    parsed,
    rawBody
  ) {
    var code =
      "http_error";

    var message =
      "The API returned HTTP " +
      status +
      ".";

    var field =
      "";

    /*
     * Phase 20 structured error:
     *
     * {
     *   "error": {
     *      "code": "...",
     *      "message": "...",
     *      "field": "..."
     *   }
     * }
     */
    if (
      parsed &&
      parsed.error &&
      typeof parsed.error ===
        "object"
    ) {
      if (
        typeof parsed.error.code ===
        "string"
      ) {
        code =
          parsed.error.code;
      }

      if (
        typeof parsed.error.message ===
        "string"
      ) {
        message =
          parsed.error.message;
      }

      if (
        typeof parsed.error.field ===
        "string"
      ) {
        field =
          parsed.error.field;
      }
    }

    return createApiError(
      message,
      status,
      rawBody,
      code,
      field
    );
  }

  /*
   * ---------------------------------------------------------------
   * Public namespace
   * ---------------------------------------------------------------
   */

  global.AhsApi = {
    ApiClient:
      ApiClient,

    ApiError:
      ApiError,

    builder:
      function (
        baseUrl,
        timeoutMs
      ) {
        return new ApiClient(
          baseUrl,
          timeoutMs
        );
      }
  };

})(
  window
);
