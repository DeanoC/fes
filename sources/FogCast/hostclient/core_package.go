package hostclient

import (
	"bytes"
	"context"
	"encoding/json"
	"fmt"
	"net/http"
	"net/url"

	"github.com/DeanoC/FogCast/corepackage"
	"github.com/DeanoC/FogCast/protocol"
)

// CorePackage reads an installed package's immutable identity and descriptor.
// It does not depend on the current library filter or next-start selection.
func (c *Client) CorePackage(ctx context.Context, id string) (corepackage.Inspection, error) {
	if protocol.ValidateDigest(id) != nil {
		return corepackage.Inspection{}, fmt.Errorf("invalid package identity")
	}
	var result corepackage.Inspection
	if err := c.getJSON(ctx, "/api/v1/core-packages/"+url.PathEscape(id), &result); err != nil {
		return result, err
	}
	if result.PackageID != id || result.Descriptor.Core.ID == "" {
		return corepackage.Inspection{}, fmt.Errorf("installed package identity changed")
	}
	return result, nil
}

// ImportCorePackage uploads a verified core package archive to POST /api/v1/core-packages.
func (c *Client) ImportCorePackage(ctx context.Context, archive []byte) (corepackage.Inspection, error) {
	if c == nil {
		return corepackage.Inspection{}, fmt.Errorf("host client is nil")
	}
	if len(archive) < 1 || int64(len(archive)) > corepackage.MaxArchiveSize {
		return corepackage.Inspection{}, fmt.Errorf("core package archive size %d out of range", len(archive))
	}
	req, err := c.NewRequest(ctx, http.MethodPost, "/api/v1/core-packages", bytes.NewReader(archive))
	if err != nil {
		return corepackage.Inspection{}, err
	}
	req.ContentLength = int64(len(archive))
	req.Header.Set("Content-Type", "application/octet-stream")
	req.Header.Set("Accept", "application/json")
	resp, err := c.libraryOperation().httpClient.Do(req)
	if err != nil {
		return corepackage.Inspection{}, err
	}
	defer resp.Body.Close()
	body, err := ReadResponseBody(resp, maxResponseBytes)
	if err != nil {
		return corepackage.Inspection{}, err
	}
	if resp.StatusCode != http.StatusOK && resp.StatusCode != http.StatusCreated {
		return corepackage.Inspection{}, APIStatusError(resp.StatusCode, body)
	}
	var result corepackage.Inspection
	if err := json.Unmarshal(body, &result); err != nil {
		return corepackage.Inspection{}, fmt.Errorf("decode core package import response: %w", err)
	}
	if protocol.ValidateDigest(result.PackageID) != nil || result.Descriptor.Core.ID == "" {
		return corepackage.Inspection{}, fmt.Errorf("invalid core package import response")
	}
	return result, nil
}
